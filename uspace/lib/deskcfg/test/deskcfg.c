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
		"appearance.sif", "appearance.bak"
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

PCUT_EXPORT(deskcfg);
