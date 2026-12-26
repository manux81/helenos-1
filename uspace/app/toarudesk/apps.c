/*
 * Copyright (c) 2026 Manuele Conti
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/** @addtogroup toarudesk
 * @{
 */
/**
 * @file Applications installed by the user
 */

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps.h"

/** Get a value from the first line, like "App: Name, Icon: name". */
static bool app_value(const char *line, const char *key, char *buf, size_t size)
{
	const char *start = strstr(line, key);
	size_t len;

	if (start == NULL)
		return false;
	start += strlen(key);
	len = strcspn(start, ",]\n");
	while (len > 0 && start[len - 1] == ' ')
		len--;
	if (len == 0 || len >= size)
		return false;
	memcpy(buf, start, len);
	buf[len] = '\0';
	return true;
}

/** Read what the first line of a program says about it.
 *
 * @param dir Directory
 * @param file Name of the file
 * @param app Place to store the result
 * @return @c false if it is not an application
 */
static bool app_read(const char *dir, const char *file, app_t *app)
{
	size_t len = strlen(file);
	char path[256];
	char line[256] = "";
	FILE *f;

	if (len < 5 || strcmp(file + len - 4, ".lua") != 0 ||
	    snprintf(path, sizeof(path), "%s/%s", dir, file) >=
	    (int) sizeof(path) ||
	    snprintf(app->cmd, sizeof(app->cmd), "/app/lua -g \"%s\"", path) >=
	    (int) sizeof(app->cmd))
		return false;

	f = fopen(path, "r");
	if (f == NULL)
		return false;
	(void) fgets(line, sizeof(line), f);
	fclose(f);
	if (!app_value(line, "App: ", app->name, sizeof(app->name))) {
		if (len - 4 >= sizeof(app->name))
			return false;
		memcpy(app->name, file, len - 4);
		app->name[len - 4] = '\0';
	}
	if (!app_value(line, "Icon: ", app->icon, sizeof(app->icon)))
		strcpy(app->icon, "applications-generic");
	return true;
}

static int compare(const void *a, const void *b)
{
	return strcmp(((const app_t *) a)->name, ((const app_t *) b)->name);
}

/** Find installed applications, those on the first disk with any.
 *
 * @param apps Place to store them
 * @param max How many fit there
 * @return Number of them
 */
int apps_find(app_t *apps, int max)
{
	struct dirent *volume;
	struct dirent *entry;
	DIR *volumes = opendir("/vol");
	char *dir_name;
	int count = 0;
	DIR *dir;

	if (volumes == NULL)
		return 0;
	while (count == 0 && (volume = readdir(volumes)) != NULL) {
		if (asprintf(&dir_name, "/vol/%s/Apps", volume->d_name) < 0)
			break;
		dir = opendir(dir_name);
		while (dir != NULL && count < max &&
		    (entry = readdir(dir)) != NULL) {
			if (app_read(dir_name, entry->d_name, &apps[count]))
				count++;
		}
		if (dir != NULL)
			closedir(dir);
		free(dir_name);
	}
	closedir(volumes);

	/* The order in a directory says nothing */
	if (count > 1)
		qsort(apps, count, sizeof(app_t), compare);
	return count;
}

/** @}
 */
