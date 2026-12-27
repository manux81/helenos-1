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

/** @addtogroup print
 * @{
 */
/**
 * @file Print files and control the print service
 */

#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <fibril.h>
#include <inttypes.h>
#include <print/dialog.h>
#include <print/file.h>
#include <print/print.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>

#define NAME "print"

static void print_syntax(void)
{
	printf("Print text files, pictures and PDF files.\n"
	    "%s <file>...               print on the default printer\n"
	    "%s -p <printer> <file>...  print on printer with this number\n"
	    "%s -d <file>               choose settings in a window\n"
	    "%s -l                      show printers and jobs\n"
	    "%s -f                      find printers in the network\n"
	    "%s -a <address> [<name>]   add printer\n"
	    "%s -r <printer>            remove printer\n"
	    "%s -s <printer>            make it the default printer\n"
	    "%s -c <job>                cancel job\n"
	    "%s -w <job>                wait until a job ends\n"
	    "Address is for example ipp://192.168.1.20/ipp/print or "
	    "file:/vol/DATA/Printed\n", NAME, NAME, NAME, NAME, NAME, NAME,
	    NAME, NAME, NAME, NAME);
}

static errno_t list_all(print_t *print)
{
	print_printer_info_t *printers;
	print_job_info_t *jobs;
	size_t count;
	errno_t rc;

	rc = print_get_printers(print, &printers, &count);
	if (rc != EOK)
		return rc;
	printf("%zu printers\n", count);
	for (size_t i = 0; i < count; i++) {
		const print_printer_info_t *p = &printers[i];

		if (p->found)
			printf("  found   %s\n          %s\n", p->name, p->uri);
		else
			printf("%c %-6" PRIu32 "  %s: %s %s\n          %s\n",
			    p->is_default ? '*' : ' ', p->id, p->name,
			    print_printer_state_name(p->state), p->message,
			    p->uri);
	}
	free(printers);

	rc = print_get_jobs(print, &jobs, &count);
	if (rc != EOK)
		return rc;
	printf("%zu jobs\n", count);
	for (size_t i = 0; i < count; i++) {
		printf("  %-6" PRIu32 "  %s on %s: %s %s\n", jobs[i].id,
		    jobs[i].params.title, jobs[i].printer,
		    print_job_state_name(jobs[i].state), jobs[i].message);
	}
	free(jobs);
	return EOK;
}

static errno_t print_one(print_t *print, print_id_t printer, const char *path)
{
	const char *title = str_rchr(path, '/');
	print_params_t params;
	doc_story_t *story;
	doc_setup_t setup;
	print_id_t id;
	doc_t *doc;
	errno_t rc;

	print_params_init(&params, title != NULL ? title + 1 : path);
	params.printer = printer;
	if (print_file_kind(path) == print_file_pdf) {
		rc = print_submit_file(print, &params, path, &id);
	} else {
		rc = print_file_load(path, &story);
		if (rc != EOK)
			return rc;
		doc_setup_init(&setup);
		rc = doc_story_layout(story, &setup, &doc);
		doc_story_destroy(story);
		if (rc != EOK)
			return rc;
		rc = print_submit_doc(print, &params, doc, 0,
		    doc_page_count(doc), &id);
		doc_destroy(doc);
	}
	if (rc == EOK)
		printf("%s: job %" PRIu32 " was added to the queue\n", path, id);
	return rc;
}

static errno_t show_dialog(const char *path)
{
	print_source_t source;
	doc_story_t *story;
	bool printed;
	errno_t rc;

	rc = print_file_load(path, &story);
	if (rc != EOK)
		return rc;
	print_source_story(story, &source);
	rc = print_dialog_run(&source, NULL, &printed);
	doc_story_destroy(story);
	return rc;
}

static errno_t wait_job(print_t *print, print_id_t id)
{
	print_job_info_t job;
	errno_t rc;

	while ((rc = print_get_job(print, id, &job)) == EOK &&
	    print_job_active(&job))
		fibril_usleep(300000);
	if (rc != EOK)
		return rc;
	printf("%s. %s\n", print_job_state_name(job.state), job.message);
	return job.state == print_job_done ? EOK : EIO;
}

static errno_t print_files(print_t *print, print_id_t printer, int count,
    char *paths[])
{
	errno_t result = EOK;

	for (int i = 0; i < count; i++) {
		errno_t rc = print_one(print, printer, paths[i]);

		if (rc == EOK)
			continue;
		printf("%s: %s\n", paths[i], rc == ENOENT ? "There is no such "
		    "file or printer" : rc == ENOTSUP ? "It is not a text, a "
		    "picture or PDF" : str_error(rc));
		result = rc;
	}
	return result;
}

int main(int argc, char *argv[])
{
	const char *arg = argc > 2 ? argv[2] : NULL;
	unsigned long num = arg != NULL ? strtoul(arg, NULL, 10) : 0;
	char option = argc > 1 && argv[1][0] == '-' ? argv[1][1] : '\0';
	print_id_t id = 0;
	print_t *print;
	errno_t rc;

	if (argc < 2 || (option != '\0' && option != 'l' && option != 'f' && arg == NULL) ||
	    (option != '\0' && str_chr("adflprscw", option) == NULL)) {
		print_syntax();
		return 1;
	}
	if (option == 'd') {
		rc = show_dialog(arg);
		if (rc != EOK)
			printf("%s: %s\n", NAME, str_error(rc));
		return rc == EOK ? 0 : 1;
	}

	rc = print_open(&print);
	if (rc != EOK) {
		printf("%s: The print service is not running.\n", NAME);
		return 1;
	}

	switch (option) {
	case 'l':
		rc = list_all(print);
		break;
	case 'f':
		rc = print_discover(print);
		/* The service listens for three seconds */
		if (rc == EOK) {
			fibril_usleep(3500000);
			rc = list_all(print);
		}
		break;
	case 'a':
		rc = print_add_printer(print, argc > 3 ? argv[3] : NULL, arg,
		    &id);
		if (rc == EOK)
			printf("Printer %" PRIu32 " was added.\n", id);
		else if (rc == ENOTSUP)
			printf("There is no driver for this address.\n");
		break;
	case 'r':
		rc = print_remove_printer(print, num);
		break;
	case 's':
		rc = print_set_default(print, num);
		break;
	case 'c':
		rc = print_cancel_job(print, num);
		if (rc == EBUSY)
			printf("The job has finished already.\n");
		break;
	case 'w':
		rc = wait_job(print, num);
		break;
	case 'p':
		rc = print_files(print, num, argc - 3, argv + 3);
		break;
	default:
		rc = print_files(print, 0, argc - 1, argv + 1);
	}
	print_close(print);
	if (rc != EOK)
		printf("%s: %s\n", NAME, str_error(rc));
	return rc == EOK ? 0 : 1;
}

/** @}
 */
