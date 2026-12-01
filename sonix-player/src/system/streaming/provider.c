#include "provider.h"
#include "src/system/library/library.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// Filled at start-up, read-only afterwards (see provider.h): no lock needed,
// which matters because the power loop asks it several times a second.
static stream_provider_t *providers[STREAM_PROVIDER_MAX];
static int provider_count;

void stream_provider_register(stream_provider_t *provider) {
	if (!provider || !provider->id) {
		return;
	}
	for (int i = 0; i < provider_count; i++) {
		if (providers[i] == provider) {
			return; // init called twice: harmless
		}
	}
	if (provider_count >= STREAM_PROVIDER_MAX) {
		fprintf(stderr, "provider: no room for %s (raise STREAM_PROVIDER_MAX)\n", provider->id);
		return;
	}
	providers[provider_count++] = provider;
}

void stream_provider_attach_gui(const char *id, const stream_provider_gui_t *gui) {
	if (!id || !gui) {
		return;
	}
	for (int i = 0; i < provider_count; i++) {
		if (strcmp(providers[i]->id, id) == 0) {
			providers[i]->gui = *gui;
			return;
		}
	}
}

int stream_provider_count(void) { return provider_count; }

const stream_provider_t *stream_provider_at(int index) { return index >= 0 && index < provider_count ? providers[index] : NULL; }

const stream_provider_t *stream_provider_for_path(const char *path) {
	if (!path || !path[0]) {
		return NULL;
	}
	for (int i = 0; i < provider_count; i++) {
		if (providers[i]->owns_path && providers[i]->owns_path(path)) {
			return providers[i];
		}
	}
	return NULL;
}

const stream_provider_t *stream_provider_for_track(const char *path) {
	const stream_provider_t *p = stream_provider_for_path(path);
	return p && p->is_track && p->is_track(path) ? p : NULL;
}

bool stream_provider_owns(const char *path) { return stream_provider_for_path(path) != NULL; }

bool track_favourite_get(const char *path) {
	const stream_provider_t *p = stream_provider_for_path(path);
	if (p)
		return !p->read_only && p->is_track && p->is_track(path) && p->fav_get && p->fav_get(path);
	return path && path[0] && library_fav_contains(path);
}

bool track_favourite_set(const char *path, const char *title, const char *artist, bool want, stream_provider_done_cb done, void *user) {
	if (!path || !path[0])
		return false;
	const stream_provider_t *p = stream_provider_for_path(path);
	if (p) {
		if (p->read_only || !p->is_track || !p->is_track(path) || !p->fav_toggle)
			return false;
		p->fav_toggle(path, want, done, user);
		return true;
	}
	if (library_fav_contains(path) != want)
		library_fav_toggle(path, title ? title : "", artist ? artist : "");
	return library_fav_contains(path) == want;
}

bool stream_provider_fill_metadata(const char *path, song_metadata_t *out) {
	const stream_provider_t *p = stream_provider_for_track(path);
	song_metadata_t extra = {0};
	if (!out || !p || !p->peek_metadata || !p->peek_metadata(path, &extra)) {
		return false;
	}
	bool changed = false;
#define FILL_DISPLAY(field)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            \
	if (!out->field[0] && extra.field[0]) {                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            \
		snprintf(out->field, sizeof(out->field), "%s", extra.field);                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   \
		changed = true;                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                \
	}
	FILL_DISPLAY(title)
	FILL_DISPLAY(artist)
	FILL_DISPLAY(album)
#undef FILL_DISPLAY
	if (changed) {
		out->has_tags = true;
	}
	return changed;
}

bool stream_provider_any_downloading(void) {
	for (int i = 0; i < provider_count; i++) {
		if (providers[i]->downloading && providers[i]->downloading()) {
			return true;
		}
	}
	return false;
}

bool stream_provider_any_network_wanted(void) {
	for (int i = 0; i < provider_count; i++) {
		if ((providers[i]->downloading && providers[i]->downloading()) || (providers[i]->network_wanted && providers[i]->network_wanted())) {
			return true;
		}
	}
	return false;
}

void stream_provider_set_root_all(const char *sd_root) {
	for (int i = 0; i < provider_count; i++) {
		if (providers[i]->set_root) {
			providers[i]->set_root(sd_root);
		}
	}
}

void stream_provider_clear_on_exit_all(void) {
	for (int i = 0; i < provider_count; i++) {
		if (providers[i]->clear_on_exit) {
			providers[i]->clear_on_exit();
		}
	}
}

void stream_provider_wipe_all(void) {
	for (int i = 0; i < provider_count; i++) {
		void (*wipe)(void) = providers[i]->wipe ? providers[i]->wipe : providers[i]->clear_on_exit;
		if (wipe) {
			wipe();
		}
	}
}

static void remove_tree_bounded(const char *dir_path, int depth) {
	if (depth > 8) {
		return;
	}
	struct stat st;
	if (lstat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
		return;
	}
	DIR *d = opendir(dir_path);
	if (!d) {
		return;
	}
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
			continue;
		}
		char child[PATH_MAX];
		int n = snprintf(child, sizeof(child), "%s/%s", dir_path, de->d_name);
		if (n <= 0 || (size_t)n >= sizeof(child)) {
			continue;
		}
		struct stat cst;
		if (lstat(child, &cst) != 0) {
			continue;
		}
		if (S_ISDIR(cst.st_mode)) {
			remove_tree_bounded(child, depth + 1);
		} else {
			unlink(child);
		}
	}
	closedir(d);
	rmdir(dir_path);
}

void stream_provider_wipe_legacy_sessions(const char *config_path) {
	if (!config_path || !config_path[0]) {
		return;
	}
	char dir[PATH_MAX];
	const char *slash = strrchr(config_path, '/');
	int dn;
	if (!slash) {
		dn = snprintf(dir, sizeof(dir), ".");
	} else if (slash == config_path) {
		dn = snprintf(dir, sizeof(dir), "/");
	} else {
		dn = snprintf(dir, sizeof(dir), "%.*s", (int)(slash - config_path), config_path);
	}
	if (dn <= 0 || (size_t)dn >= sizeof(dir)) {
		return;
	}
	static const char *const LEGACY_SESSIONS[] = {
		"yandex_session.ini",
		"yandex_session.ini.tmp",
		"zvuk_session.ini",
		"zvuk_session.ini.tmp",
	};
	for (size_t i = 0; i < sizeof(LEGACY_SESSIONS) / sizeof(LEGACY_SESSIONS[0]); i++) {
		char path[PATH_MAX];
		int n = snprintf(path, sizeof(path), "%s/%s", strcmp(dir, "/") == 0 ? "" : dir, LEGACY_SESSIONS[i]);
		if (n > 0 && (size_t)n < sizeof(path)) {
			unlink(path);
		}
	}
}

void stream_provider_wipe_legacy_card(const char *sd_root, bool writable) {
	if (!sd_root || !sd_root[0]) {
		return;
	}
	size_t root_len = strlen(sd_root);
	while (root_len > 1 && sd_root[root_len - 1] == '/') {
		root_len--;
	}
	static const char *const LEGACY_CACHES[] = {
		".local/yandex-cache",
		".local/zvuk-cache",
	};
	for (size_t i = 0; i < sizeof(LEGACY_CACHES) / sizeof(LEGACY_CACHES[0]); i++) {
		char cache_path[PATH_MAX];
		int n = snprintf(cache_path, sizeof(cache_path), "%.*s/%s", (int)root_len, sd_root, LEGACY_CACHES[i]);
		if (n > 0 && (size_t)n < sizeof(cache_path)) {
			library_forget_under(cache_path);
			if (writable) {
				remove_tree_bounded(cache_path, 0);
			}
		}
	}
	if (!writable) {
		return;
	}
	static const char *const LEGACY_FILES[] = {
		".local/yandex-saved.tsv",
		".local/zvuk-saved.tsv",
		"zvuk_token.txt",
		"zvuk_token.txt.txt",
		"zvuk_token.txt.bad",
		"zvuk_token.txt.txt.bad",
	};
	for (size_t i = 0; i < sizeof(LEGACY_FILES) / sizeof(LEGACY_FILES[0]); i++) {
		char file_path[PATH_MAX];
		int n = snprintf(file_path, sizeof(file_path), "%.*s/%s", (int)root_len, sd_root, LEGACY_FILES[i]);
		if (n > 0 && (size_t)n < sizeof(file_path)) {
			unlink(file_path);
		}
	}
}
