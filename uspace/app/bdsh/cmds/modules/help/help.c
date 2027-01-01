/*
 * Copyright (c) 2008 Tim Post
 * Copyright (c) 2011 Martin Sucha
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

#include <adt/odict.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <str.h>
#include <fmtutil.h>

#include "config.h"
#include "entry.h"
#include "help.h"
#include "cmds.h"
#include "modules.h"
#include "builtins.h"
#include "errors.h"
#include "util.h"

static const char *cmdname = "help";
extern const char *progname;

void help_cmd_help(unsigned int level)
{
	if (level == HELP_SHORT) {
		printf(
		    "\n  %s [command] <extended>\n"
		    "  Use help [command] extended for detailed help on [command] "
		    ", even `help'\n\n", cmdname);
	} else {
		printf(
		    "\n  `%s' - shows help for commands\n"
		    "  Examples:\n"
		    "   %s [command]           Show help for [command]\n"
		    "   %s [command] extended  Show extended help for [command]\n"
		    "\n  If no argument is given to %s, a list of commands are shown\n\n",
		    cmdname, cmdname, cmdname, cmdname);
	}

	return;
}

static void help_commands(void)
{
	builtin_t *cmd;
	module_t *mod;

	if (!odict_empty(&alias_dict)) {
		printf("\n  Shell aliases\n");
		for (odlink_t *link = odict_first(&alias_dict); link != NULL;
		    link = odict_next(link, &alias_dict)) {
			alias_t *alias = odict_get_instance(link, alias_t, odict);
			printf("   %-16s\t%s\n", alias->name, alias->value);
		}
	}

	printf("\n  Bdsh built-in commands:\n");
	printf("  ------------------------------------------------------------\n");

	/* First, show a list of built in commands that are available in this mode */
	for (cmd = builtins; cmd->name != NULL; cmd++) {
		if (alias_lookup(cmd->name))
			continue;
		if (is_builtin_alias(cmd->name))
			printf("   %-16s\tAlias for `%s'\n", cmd->name,
			    alias_for_builtin(cmd->name));
		else
			printf("   %-16s\t%s\n", cmd->name, cmd->desc);
	}

	/* Now, show a list of module commands that are available in this mode */
	for (mod = modules; mod->name != NULL; mod++) {
		if (alias_lookup(mod->name))
			continue;
		if (is_module_alias(mod->name))
			printf("   %-16s\tAlias for `%s'\n", mod->name,
			    alias_for_module(mod->name));
		else
			printf("   %-16s\t%s\n", mod->name, mod->desc);
	}

	printf("\n  Try %s %s for more information on how `%s' works.\n\n",
	    cmdname, cmdname, cmdname);
}

static void help_keys(void)
{
	printf("Editing a command\n"
	    "  Left/Right, Ctrl-B/F      Move one character\n"
	    "  Ctrl-Left/Right, Alt-B/F  Move one word\n"
	    "  Home/End, Ctrl-A/E        Go to start/end of line\n"
	    "  Shift + movement          Select text. Ctrl-Shift-A selects all\n"
	    "  Ctrl-C/X/V                Copy selection, cut or paste\n"
	    "  Ctrl-U/K                  Cut to start/end of line\n"
	    "  Ctrl-W, Ctrl-Backspace    Cut previous word\n"
	    "  Alt-D, Ctrl-Delete        Cut next word\n"
	    "  Ctrl-Y, Ctrl-T            Restore last cut, swap characters\n"
	    "  Ctrl-Z, Ctrl-Shift-Z      Undo, redo\n"
	    "History and completion\n"
	    "  Up/Down                   Recall by prefix. Down restores the draft\n"
	    "  Ctrl-P/N                  Browse all commands\n"
	    "  Ctrl-R                    Search history. Type to filter\n"
	    "  Ctrl-R/S, Up/Down         Older/newer match during a search\n"
	    "  Enter, Tab, Esc           Run match, edit match, cancel search\n"
	    "  Right at end              Accept a dim suggestion\n"
	    "  Tab, Ctrl-Tab             Complete, cycle forward/back. Esc cancels\n"
	    "  Ctrl-L                    Clear screen and redraw the line\n"
	    "  Ctrl-C without selection  Discard input\n"
	    "  Ctrl-D                    Delete at cursor, exit on empty line\n");
}

static void help_survival(void)
{
	print_wrapped_console(
	    "Type 'help keys' for keyboard shortcuts or 'help commands' for "
	    "built-ins. Use 'help ls extended' for detailed command help. "
	    "External programs live in /app. Commands in a volume's Commands "
	    "directory can also be run by name.\n\n"
	    "Press Tab to complete commands and paths. Type a prefix and press "
	    "Up to recall a command, or press Ctrl-R to search anywhere in "
	    "history. Use 'history' to list recent commands and 'color' to see "
	    "the available prompt colors.\n\n"
	    "Page Up and Page Down scroll the terminal. Outside the desktop "
	    "use F1-F11 to switch virtual consoles.\n", ALIGN_LEFT);
}

int cmd_help(char *argv[])
{
	int argc = cli_count_args(argv);

	if (argc > 3) {
		printf("\nToo many arguments to `%s', try:\n", cmdname);
		help_cmd_help(HELP_SHORT);
		return CMD_FAILURE;
	}

	if (argc == 1) {
		help_survival();
		return CMD_SUCCESS;
	}

	const char *name = argv[1];
	if (!str_cmp(name, "keys")) {
		help_keys();
		return CMD_SUCCESS;
	}
	if (!str_cmp(name, "commands")) {
		help_commands();
		return CMD_SUCCESS;
	}

	/* Follow the same precedence as command execution. */
	alias_t *alias = alias_lookup(name);
	if (alias) {
		printf("%s is an alias for '%s'.\n", name, alias->value);
		return CMD_SUCCESS;
	}

	int level = argc == 3 && !str_cmp(argv[2], "extended") ?
	    HELP_LONG : HELP_SHORT;
	int id = is_builtin(name);
	if (id >= 0) {
		help_builtin(id, level);
		return CMD_SUCCESS;
	}
	id = is_module(name);
	if (id >= 0) {
		help_module(id, level);
		return CMD_SUCCESS;
	}

	printf("Invalid topic %s\n", name);
	return CMD_FAILURE;
}
