#include "config.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// A player's settings are a handful of short strings, so a fixed table keeps
// the whole thing allocation-free, which matters more on a device with ten
// megabytes free than an unbounded number of entries would.
//
// A full table is not an error anybody sees: config_set() drops every further
// key with only a line in the log, and the symptom is a setting that will not
// stick -- the switch moves, the value is never stored, and the getter keeps
// returning its default. So the size is counted rather than guessed: 126 keys
// written as literals in the source, plus band0..9 for the equaliser and v0..9
// for MSEB, is about 146 fixed entries, so 384 leaves room to spare.
#define CONFIG_MAX_ENTRIES 384

#define CONFIG_SECTION_LEN 32
#define CONFIG_KEY_LEN 32
#define CONFIG_VALUE_LEN 128

typedef struct {
	char section[CONFIG_SECTION_LEN];
	char key[CONFIG_KEY_LEN];
	char value[CONFIG_VALUE_LEN];
} config_entry_t;

static config_entry_t g_entries[CONFIG_MAX_ENTRIES];
static int g_count;
static char g_path[512];
static bool g_dirty;
static uint64_t g_revision;

// RAM access is short; slow saves hold only io_lock, never table_lock.
static pthread_mutex_t table_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t io_lock = PTHREAD_MUTEX_INITIALIZER;
static bool set_locked(const char *section, const char *key, const char *value);

const char *config_path_copy(char *out, size_t size) {
	if (!out || !size)
		return NULL;
	pthread_mutex_lock(&table_lock);
	bool present = g_path[0];
	snprintf(out, size, "%s", g_path);
	pthread_mutex_unlock(&table_lock);
	return present ? out : NULL;
}

// Trims leading and trailing whitespace in place, returning the new start.
static char *trim(char *s) {
	while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
		s++;
	}

	char *end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) {
		end--;
	}
	*end = '\0';

	return s;
}

static config_entry_t *find_entry(const char *section, const char *key) {
	for (int i = 0; i < g_count; i++) {
		if (strcmp(g_entries[i].section, section) == 0 && strcmp(g_entries[i].key, key) == 0) {
			return &g_entries[i];
		}
	}
	return NULL;
}

static bool init_locked(const char *path) {
	g_revision++;
	g_count = 0;
	g_dirty = false;
	g_path[0] = '\0';

	if (!path || !path[0]) {
		return false;
	}
	snprintf(g_path, sizeof(g_path), "%s", path);

	FILE *f = fopen(g_path, "r");
	if (!f) {
		printf("config: %s not there yet, starting from defaults\n", g_path);
		return false;
	}

	char line[256];
	char section[CONFIG_SECTION_LEN] = "";

	while (fgets(line, sizeof(line), f)) {
		char *text = trim(line);

		if (text[0] == '\0' || text[0] == '#' || text[0] == ';') {
			continue; // blank or comment
		}

		if (text[0] == '[') {
			char *close = strchr(text, ']');
			if (close) {
				*close = '\0';
				snprintf(section, sizeof(section), "%s", trim(text + 1));
			}
			continue;
		}

		char *equals = strchr(text, '=');
		if (!equals) {
			continue; // not a key/value line; ignore rather than fail the load
		}

		*equals = '\0';
		set_locked(section, trim(text), trim(equals + 1));
	}

	fclose(f);
	g_dirty = false; // what was just read is by definition already on disk

	printf("config: loaded %d settings from %s\n", g_count, g_path);
	return true;
}

bool config_init(const char *path) {
	pthread_mutex_lock(&io_lock);
	pthread_mutex_lock(&table_lock);
	bool ok = init_locked(path);
	pthread_mutex_unlock(&table_lock);
	pthread_mutex_unlock(&io_lock);
	return ok;
}

// The result belongs to the caller and cannot change under another writer.
const char *config_get_copy(const char *section, const char *key, const char *fallback, char *out, size_t size) {
	if (!section || !key || !out || !size)
		return NULL;
	pthread_mutex_lock(&table_lock);
	config_entry_t *entry = find_entry(section, key);
	const char *value = entry ? entry->value : fallback;
	if (value)
		snprintf(out, size, "%s", value);
	else
		out[0] = '\0';
	pthread_mutex_unlock(&table_lock);
	return value ? out : NULL;
}

long config_get_int(const char *section, const char *key, long fallback) {
	char text[CONFIG_VALUE_LEN];
	const char *value = config_get_copy(section, key, NULL, text, sizeof(text));
	if (!value || !value[0])
		return fallback;
	char *end = NULL;
	long parsed = strtol(value, &end, 10);
	return (end && end != value) ? parsed : fallback;
}

bool config_get_bool(const char *section, const char *key, bool fallback) {
	char text[CONFIG_VALUE_LEN];
	const char *value = config_get_copy(section, key, NULL, text, sizeof(text));
	if (!value || !value[0]) {
		return fallback;
	}

	return value[0] == '1' || value[0] == 't' || value[0] == 'T' || value[0] == 'y' || value[0] == 'Y';
}

// Called only with table_lock held. False leaves the original entry intact.
static bool set_locked(const char *section, const char *key, const char *value) {
	config_entry_t *entry = find_entry(section, key);
	if (entry) {
		if (strcmp(entry->value, value) == 0)
			return true;
	} else {
		if (g_count >= CONFIG_MAX_ENTRIES) {
			fprintf(stderr, "config: no room for %s/%s\n", section, key);
			return false;
		}
		entry = &g_entries[g_count++];
		snprintf(entry->section, sizeof(entry->section), "%s", section);
		snprintf(entry->key, sizeof(entry->key), "%s", key);
	}
	snprintf(entry->value, sizeof(entry->value), "%s", value);
	g_dirty = true;
	g_revision++;
	return true;
}

void config_set(const char *section, const char *key, const char *value) {
	if (!section || !key || !value)
		return;
	pthread_mutex_lock(&table_lock);
	set_locked(section, key, value);
	pthread_mutex_unlock(&table_lock);
}

void config_set_int(const char *section, const char *key, long value) {
	char text[32];
	snprintf(text, sizeof(text), "%ld", value);
	config_set(section, key, text);
}

void config_set_bool(const char *section, const char *key, bool value) {
	config_set(section, key, value ? "1" : "0");
}

// Atomic replacement plus checked file/directory sync. A failed save remains
// dirty; a concurrent RAM update is never acknowledged by an older snapshot.
bool config_save(void) {
	pthread_mutex_lock(&io_lock);
	pthread_mutex_lock(&table_lock);
	if (!g_path[0] || !g_dirty) {
		pthread_mutex_unlock(&table_lock);
		pthread_mutex_unlock(&io_lock);
		return true;
	}
	int count = g_count;
	uint64_t revision = g_revision;
	char path[sizeof(g_path)];
	snprintf(path, sizeof(path), "%s", g_path);
	config_entry_t *entries = malloc((count ? count : 1) * sizeof(*entries));
	if (entries)
		memcpy(entries, g_entries, count * sizeof(*entries));
	pthread_mutex_unlock(&table_lock);
	bool ok = false;
	if (!entries)
		goto done;
	char temp[560], directory[512];
	snprintf(temp, sizeof(temp), "%s.tmp", path);
	snprintf(directory, sizeof(directory), "%s", path);
	char *slash = strrchr(directory, '/');
	if (!slash)
		snprintf(directory, sizeof(directory), ".");
	else if (slash == directory)
		slash[1] = '\0';
	else
		*slash = '\0';
	FILE *f = fopen(temp, "w");
	if (!f)
		goto done;
	fprintf(f, "# sonix_player settings. Rewritten by the player; hand edits are read back.\n");
	for (int i = 0; i < count; i++) {
		bool started = false;
		for (int j = 0; j < i; j++) {
			if (!strcmp(entries[j].section, entries[i].section)) {
				started = true;
				break;
			}
		}
		if (started)
			continue;
		fprintf(f, "\n[%s]\n", entries[i].section);
		for (int j = i; j < count; j++) {
			if (!strcmp(entries[j].section, entries[i].section))
				fprintf(f, "%s = %s\n", entries[j].key, entries[j].value);
		}
	}
	ok = !ferror(f) && fflush(f) == 0 && fsync(fileno(f)) == 0;
	if (fclose(f) != 0)
		ok = false;
	if (ok)
		ok = rename(temp, path) == 0;
	if (ok) {
		int fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		ok = fd >= 0;
		if (fd >= 0) {
			if (fsync(fd) != 0)
				ok = false;
			if (close(fd) != 0)
				ok = false;
		}
	}
	if (!ok)
		unlink(temp);
	if (ok) {
		pthread_mutex_lock(&table_lock);
		if (g_revision == revision)
			g_dirty = false;
		pthread_mutex_unlock(&table_lock);
	}
done:
	free(entries);
	if (!ok)
		fprintf(stderr, "config: settings save failed; changes remain dirty\n");
	pthread_mutex_unlock(&io_lock);
	return ok;
}
