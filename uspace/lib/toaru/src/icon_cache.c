/**
 * @brief icon_cache - caches icons
 *
 * Used be a few different applications.
 * Probably needs scaling?
 *
 * @copyright
 * This file is part of ToaruOS and is released under the terms
 * of the NCSA / University of Illinois License - see LICENSE.md
 * Copyright (C) 2018 K. Lange
 */
#include <stdlib.h>
#include <stdio.h>
#ifndef TOARU_HELENOS
#include <fcntl.h>
#include <unistd.h>
#else
#include <toaru/helenos.h>
#endif

#include <toaru/graphics.h>
#include <toaru/hashmap.h>

#ifdef TOARU_HELENOS
#include <toaru/list.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#define TOARU_READABLE(p) toaru_file_exists(p)
#else
#define TOARU_READABLE(p) (access((p), R_OK) == 0)
#endif

static hashmap_t * icon_cache_16;
static hashmap_t * icon_cache_48;

static char * icon_directories_16[] = {
	"/usr/share/icons/16",
	"/usr/share/icons/24",
	"/usr/share/icons/48",
	"/usr/share/icons",
	"/usr/share/icons/external",
	NULL
};

static char * icon_directories_48[] = {
	"/usr/share/icons/48",
	"/usr/share/icons/24",
	"/usr/share/icons/16",
	"/usr/share/icons",
	"/usr/share/icons/external",
	NULL
};

static char * prefixes[] = {
	"png",
	"bmp",
	NULL
};

#ifdef TOARU_HELENOS
/* Initialized on first use */
static void _init_caches(void) {
	if (icon_cache_16) return;
#else
__attribute__((constructor))
static void _init_caches(void) {
#endif
	icon_cache_16 = hashmap_create(10);
	{ /* Generic fallback icon */
		sprite_t * app_icon = malloc(sizeof(sprite_t));
		load_sprite(app_icon, "/usr/share/icons/16/applications-generic.png");
		hashmap_set(icon_cache_16, "generic", app_icon);
	}

	icon_cache_48 = hashmap_create(10);
	{ /* Generic fallback icon */
		sprite_t * app_icon = malloc(sizeof(sprite_t));
		load_sprite(app_icon, "/usr/share/icons/48/applications-generic.png");
		hashmap_set(icon_cache_48, "generic", app_icon);
	}
}


#ifdef TOARU_HELENOS
/** Draw icons again after a change of the theme. Sprites stay valid. */
static void _update_icons(hashmap_t * icon_cache, int size) {
	list_t * names = hashmap_keys(icon_cache);
	foreach(node, names) {
		sprite_t * old = hashmap_get(icon_cache, node->value);
		sprite_t * icon = toaru_icon_sprite(node->value, size);
		if (icon && old && old->width == icon->width && old->height == icon->height)
			memcpy(old->bitmap, icon->bitmap, 4 * icon->width * icon->height);
		if (icon) sprite_free(icon);
	}
	list_free(names);
	free(names);
}

static void _check_theme(void) {
	static unsigned drawn;
	if (drawn == theme_version) return;
	drawn = theme_version;
	_update_icons(icon_cache_16, 16);
	_update_icons(icon_cache_48, 48);
}
#endif

static sprite_t * icon_get_int(const char * name, hashmap_t * icon_cache, char ** icon_directories) {

	if (!strcmp(name,"")) {
		/* If a window doesn't have an icon set, return the generic icon */
		return hashmap_get(icon_cache, "generic");
	}

	/* Check the icon cache */
	sprite_t * icon = hashmap_get(icon_cache, (void*)name);

#ifdef TOARU_HELENOS
	/* Most icons are drawn, images are used only for the others */
	if (!icon) {
		icon = toaru_icon_sprite(name, icon_cache == icon_cache_16 ? 16 : 48);
		if (icon) hashmap_set(icon_cache, (void*)name, icon);
	}
#endif

	if (!icon) {
		/* We don't have an icon cached for this identifier, try search */
		int i = 0;
		char path[100];
		while (icon_directories[i]) {
			/* Check each path... */
			char ** prefix = prefixes;
			while (*prefix) {
				sprintf(path, "%s/%s.%s", icon_directories[i], name, *prefix);
				if (TOARU_READABLE(path)) {
					/* And if we find one, cache it */
					icon = malloc(sizeof(sprite_t));
					load_sprite(icon, path);
					hashmap_set(icon_cache, (void*)name, icon);
					return icon;
				}
				prefix++;
			}
			i++;
		}

		/* If we've exhausted our search paths, just return the generic icon */
		icon = hashmap_get(icon_cache, "generic");
		hashmap_set(icon_cache, (void*)name, icon);
	}

	/* We have an icon, return it */
	return icon;
}

sprite_t * icon_get_16(const char * name) {
#ifdef TOARU_HELENOS
	_init_caches();
	_check_theme();
#endif
	return icon_get_int(name, icon_cache_16, icon_directories_16);
}

sprite_t * icon_get_48(const char * name) {
#ifdef TOARU_HELENOS
	_init_caches();
	_check_theme();
#endif
	return icon_get_int(name, icon_cache_48, icon_directories_48);
}
