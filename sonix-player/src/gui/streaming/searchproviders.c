#include "src/gui/library/listacts.h"
#include "src/gui/library/searchsource.h"
#include "src/gui/streaming/podcastcard.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/streaming/qobuzpage.h"
#include "src/gui/streaming/subsonicpage.h"
#include "src/gui/streaming/tidalpage.h"
#include "src/system/streaming/podcast.h"
#include "src/system/streaming/qobuz.h"
#include "src/system/streaming/subsonic.h"
#include "src/system/streaming/tidal.h"
#include <stdio.h>
#include <stdlib.h>

// These adapters retain each client's native data and hand actions back to its
// own page/engine. They do not change account, queue or cache ownership.
static bool tidal_ready(void) { return tidal_configured() && tidal_logged_in(); }
static bool qobuz_ready(void) { return qobuz_configured() && qobuz_logged_in(); }


static void tidal_fetch(const char *query, search_result_t *out, bool (*current)(unsigned)) {
	if (current(out->serial)) {
		tidal_track_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? tidal_search_tracks(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			char id[40];
			snprintf(id, sizeof(id), "%ld", data[i].id);
			search_result_add(out, 0, id, data[i].title, data[i].artist, &data[i], sizeof(*data));
		}
		free(data);
	}
	if (current(out->serial)) {
		tidal_album_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? tidal_search_albums(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			search_result_add(out, 1, data[i].id_text, data[i].title, data[i].artist, NULL, 0);
		}
		free(data);
	}
	if (current(out->serial)) {
		tidal_artist_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? tidal_search_artists(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			char id[40];
			snprintf(id, sizeof(id), "%ld", data[i].id);
			search_result_add(out, 2, id, data[i].name, "", NULL, 0);
		}
		free(data);
	}
}

static void qobuz_fetch(const char *query, search_result_t *out, bool (*current)(unsigned)) {
	if (current(out->serial)) {
		qobuz_track_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? qobuz_search_tracks(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			char id[40];
			snprintf(id, sizeof(id), "%ld", data[i].id);
			search_result_add(out, 0, id, data[i].title, data[i].artist, &data[i], sizeof(*data));
		}
		free(data);
	}
	if (current(out->serial)) {
		qobuz_album_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? qobuz_search_albums(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			search_result_add(out, 1, data[i].id_text, data[i].title, data[i].artist, NULL, 0);
		}
		free(data);
	}
	if (current(out->serial)) {
		qobuz_artist_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? qobuz_search_artists(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			char id[40];
			snprintf(id, sizeof(id), "%ld", data[i].id);
			search_result_add(out, 2, id, data[i].name, "", NULL, 0);
		}
		free(data);
	}
}

static void subsonic_fetch(const char *query, search_result_t *out, bool (*current)(unsigned)) {
	if (current(out->serial)) {
		subsonic_track_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? subsonic_search_tracks(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			search_result_add(out, 0, data[i].id, data[i].title, data[i].artist, &data[i], sizeof(*data));
		}
		free(data);
	}
	if (current(out->serial)) {
		subsonic_album_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? subsonic_search_albums(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			search_result_add(out, 1, data[i].id, data[i].title, data[i].artist, NULL, 0);
		}
		free(data);
	}
	if (current(out->serial)) {
		subsonic_artist_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
		int n = data ? subsonic_search_artists(query, 0, data, SEARCH_PREVIEW) : -1;
		if (n < 0)
			out->failed = true;
		for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
			search_result_add(out, 2, data[i].id, data[i].name, "", NULL, 0);
		}
		free(data);
	}
}

static void podcast_fetch(const char *query, search_result_t *out, bool (*current)(unsigned)) {
	if (!current(out->serial))
		return;
	podcast_feed_t *data = calloc(SEARCH_PREVIEW, sizeof(*data));
	int n = data ? podcast_search(query, data, SEARCH_PREVIEW) : -1;
	if (n < 0)
		out->failed = true;
	for (int i = 0; i < n && i < SEARCH_PREVIEW; i++) {
		char id[40];
		snprintf(id, sizeof(id), "%lld", data[i].id);
		search_result_add(out, SEARCH_PODCAST, id, data[i].title, data[i].author, &data[i], sizeof(*data));
	}
	free(data);
}
static void podcast_open(const search_result_t *r, int at, const char *query) {
	(void)query;
	if (r->hits[at].data)
		podcastcard_open_feed(r->hits[at].data);
}

static const search_source_t sources[] = {
	{HOME_TIDAL, "tidal", 7, tidal_ready, tidal_fetch, tidalpage_search_results_kind, tidalpage_search_open_hit, tidalpage_search_path},
	{HOME_QOBUZ, "qobuz", 7, qobuz_ready, qobuz_fetch, qobuzpage_search_results_kind, qobuzpage_search_open_hit, qobuzpage_search_path},
	{HOME_SUBSONIC, "subsonic", 7, subsonic_logged_in, subsonic_fetch, subsonicpage_search_results_kind, subsonicpage_search_open_hit, subsonicpage_search_path},
	{HOME_PODCASTS, "podcasts", 1u << SEARCH_PODCAST, podcast_configured, podcast_fetch, podcastpage_search_results_kind, podcast_open, NULL},
};
_Static_assert(sizeof(sources) / sizeof(sources[0]) <= SEARCH_SOURCE_MAX, "search source capacity");
int search_source_count(void) { return sizeof(sources) / sizeof(sources[0]); }
const search_source_t *search_source_at(int i) { return i >= 0 && i < search_source_count() ? &sources[i] : NULL; }
const search_source_t *search_source_home(home_item_t home) {
	for (int i = 0; i < search_source_count(); i++)
		if (sources[i].home == home)
			return &sources[i];
	return NULL;
}
