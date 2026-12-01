#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#define CONFIG_VALUE_SIZE 128

// Settings that survive a power cycle.
//
// On the device this lives at /usr/data/device_config.ini -- the UBIFS
// partition, which is the only writable place that is always there (the rootfs
// is read-only and the card may not be inserted). The format is a plain INI so
// it can be read and edited over ADB without any tooling:
//
//     [ui]
//     theme = dark
//
//     [clock]
//     configured = 1
//     last_seen = 1786000000
//
// Everything is held in memory; config_save() rewrites the file atomically, so
// file and parent-directory sync are checked before reporting success.
// Set/get are serialized; save writes a snapshot without locking RAM for I/O.

// Loads the file. A missing or unreadable file is not an error: the defaults
// passed to the getters are used and the file appears on the first save.
bool config_init(const char *path);

// Copies under the store lock; the returned pointer is out, or NULL when
// absent with a NULL fallback. Keep out alive for every use of the result.
const char *config_get_copy(const char *section, const char *key, const char *fallback, char *out, size_t size);
long config_get_int(const char *section, const char *key, long fallback);
bool config_get_bool(const char *section, const char *key, bool fallback);

// The setters only touch memory. Call config_save() to put them on disk.
void config_set(const char *section, const char *key, const char *value);
void config_set_int(const char *section, const char *key, long value);
void config_set_bool(const char *section, const char *key, bool value);

// Writes the file if anything changed since the last save. Returns false when
// the file could not be written (read-only filesystem, no space).
bool config_save(void);

// Where the settings are being kept, or NULL if config_init() was never called.
const char *config_path_copy(char *out, size_t size);

#endif /* CONFIG_H */
