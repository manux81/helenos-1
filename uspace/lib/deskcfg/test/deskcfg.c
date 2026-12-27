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

#include <deskcfg.h>
#include <errno.h>
#include <pcut/pcut.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>

PCUT_INIT;

PCUT_TEST_SUITE(deskcfg);

static char dir[64];

PCUT_TEST_BEFORE
{
	str_cpy(dir, sizeof(dir), "/tmp/deskcfgXXXXXX");
	(void) tmpnam(dir);
	(void) vfs_link_path(dir, KIND_DIRECTORY, NULL);
	(void) deskcfg_set_dir(dir);
}

PCUT_TEST_AFTER
{
	static const char *const names[] = {
		"appearance.sif", "appearance.bak", "startup.sif",
		"startup.bak", "state.sif", "state.bak"
	};
	char path[128];

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		(void) snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
		(void) vfs_unlink_path(path);
	}
	(void) vfs_unlink_path(dir);
}

/** Destroy one of saved files */
static void damage(const char *name)
{
	char path[128];
	FILE *f;

	(void) snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "w");
	if (f != NULL) {
		(void) fprintf(f, "[sif](");
		(void) fclose(f);
	}
}

/** Appearance is loaded as it was saved */
PCUT_TEST(appearance)
{
	uint32_t value = 0;

	PCUT_ASSERT_TRUE(deskcfg_load_appearance(&value) != EOK);
	PCUT_ASSERT_ERRNO_VAL(EOK, deskcfg_save_appearance(0xf0b95a01));
	PCUT_ASSERT_ERRNO_VAL(EOK, deskcfg_load_appearance(&value));
	PCUT_ASSERT_INT_EQUALS(0xf0b95a01, value);
}

/** The copy is used if the file is damaged */
PCUT_TEST(damaged)
{
	uint32_t value = 0;

	PCUT_ASSERT_ERRNO_VAL(EOK, deskcfg_save_appearance(0x12345601));
	damage("appearance.sif");
	PCUT_ASSERT_ERRNO_VAL(EOK, deskcfg_load_appearance(&value));
	PCUT_ASSERT_INT_EQUALS(0x12345601, value);
	damage("appearance.bak");
	PCUT_ASSERT_TRUE(deskcfg_load_appearance(&value) != EOK);
}

static void new_entry(startup_entry_t *entry, const char *path)
{
	memset(entry, 0, sizeof(*entry));
	str_cpy(entry->path, sizeof(entry->path), path);
	str_cpy(entry->name, sizeof(entry->name), "A \"name\" & <x>");
	entry->mode = startup_widget;
	entry->delay = 7;
	entry->enabled = true;
	entry->restore = true;
}

/** Applications are loaded as they were saved */
PCUT_TEST(startup_put_find)
{
	startup_entry_t entry;
	startup_entry_t found;
	startup_entry_t *entries;
	size_t count = 1;

	PCUT_ASSERT_ERRNO_VAL(EOK, startup_load(&entries, &count));
	PCUT_ASSERT_INT_EQUALS(0, count);

	new_entry(&entry, "/a");
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&entry));
	new_entry(&entry, "/b");
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&entry));
	entry.mode = startup_minimized;
	entry.delay = 1;
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&entry));

	/* The path is not there twice */
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_load(&entries, &count));
	PCUT_ASSERT_INT_EQUALS(2, count);
	free(entries);

	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/a", &found));
	PCUT_ASSERT_STR_EQUALS("A \"name\" & <x>", found.name);
	PCUT_ASSERT_INT_EQUALS(startup_widget, found.mode);
	PCUT_ASSERT_INT_EQUALS(7, found.delay);
	PCUT_ASSERT_TRUE(found.enabled);
	PCUT_ASSERT_TRUE(found.restore);
	PCUT_ASSERT_FALSE(found.has_pos);
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/b", &found));
	PCUT_ASSERT_INT_EQUALS(startup_minimized, found.mode);

	PCUT_ASSERT_ERRNO_VAL(EOK, startup_remove("/a"));
	PCUT_ASSERT_ERRNO_VAL(ENOENT, startup_find("/a", &found));
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/b", &found));
	entry.path[0] = 'x';
	PCUT_ASSERT_ERRNO_VAL(EINVAL, startup_put(&entry));
}

/** Nothing starts before the user allows it */
PCUT_TEST(startup_request)
{
	startup_entry_t entry;
	startup_entry_t found;

	new_entry(&entry, "/a");
	entry.requested = true;
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&entry));
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/a", &found));
	PCUT_ASSERT_TRUE(found.requested);
	PCUT_ASSERT_FALSE(found.enabled);
}

/** Positions and failures are kept separately */
PCUT_TEST(startup_state)
{
	startup_entry_t entry;
	startup_entry_t found;

	new_entry(&entry, "/a");
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&entry));
	entry.has_pos = true;
	entry.x = -5;
	entry.y = 300;
	entry.failures = 2;
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_save_state(&entry));
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_save_unfinished(1));
	PCUT_ASSERT_INT_EQUALS(1, startup_load_unfinished());
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/a", &found));
	PCUT_ASSERT_TRUE(found.has_pos);
	PCUT_ASSERT_INT_EQUALS(-5, found.x);
	PCUT_ASSERT_INT_EQUALS(300, found.y);
	PCUT_ASSERT_INT_EQUALS(2, found.failures);

	/* The user has enabled it again */
	found.failures = 0;
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_put(&found));
	PCUT_ASSERT_ERRNO_VAL(EOK, startup_find("/a", &found));
	PCUT_ASSERT_INT_EQUALS(0, found.failures);
	PCUT_ASSERT_TRUE(found.has_pos);
}

PCUT_EXPORT(deskcfg);
