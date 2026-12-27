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

/** @addtogroup diskutil
 * @{
 */
/** @file Disk Utility
 *
 * Shows disks, volumes and how much space is used. Allows to initialize
 * a disk, create, erase and delete partitions, mount and unmount volumes.
 */

#include <adt/list.h>
#include <capa.h>
#include <errno.h>
#include <fdisk.h>
#include <fibril.h>
#include <gfx/color.h>
#include <gfx/font.h>
#include <gfx/render.h>
#include <gfx/text.h>
#include <gfx/typeface.h>
#include <inttypes.h>
#include <io/kbd_event.h>
#include <io/keycode.h>
#include <io/label.h>
#include <io/pos_event.h>
#include <loc.h>
#include <macros.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <str_error.h>
#include <toaru/frame.h>
#include <ui/control.h>
#include <ui/fixed.h>
#include <ui/list.h>
#include <ui/msgdialog.h>
#include <ui/pbutton.h>
#include <ui/promptdialog.h>
#include <ui/resource.h>
#include <ui/selectdialog.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/vector.h>
#include <ui/window.h>
#include <vbd.h>
#include <vgfx/canvas.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include <vfs/vfs.h>
#include <vfs/vfs_mtab.h>
#include <vol.h>

#define NAME "diskutil"

enum {
	/** Dimensions of application area */
	app_width = 700,
	app_height = 420,
	/** List of disks */
	side_w = 220,
	row_h = 22,
	rows = 17,
	list_y = 8,
	/** Details */
	pane_x = side_w + 18,
	pane_w = app_width - pane_x - 18,
	bar_y = 84,
	bar_h = 24,
	info_y = 160,
	info_row_h = 22,
	info_rows = 6,
	btn_y = app_height - 72,
	btn_h = 26,
	btn_w = 104,
	title_size = 19,
	/** Refresh period in microseconds */
	refresh_period = 3000000
};

typedef enum {
	clr_face,
	clr_text,
	clr_dim,
	clr_side,
	clr_sel,
	clr_sel_text,
	clr_line,
	clr_box,
	clr_free,
	clr_used,
	clr_part1,
	clr_part2,
	clr_part3,
	clr_count
} color_id_t;

/** Get color in the current theme. */
static uint32_t color_rgb(color_id_t id)
{
	const uint32_t rgb[clr_count] = {
		[clr_face] = THEME_FACE,
		[clr_text] = THEME_TEXT,
		[clr_dim] = THEME_TEXT_DIM,
		[clr_side] = THEME_PAPER,
		[clr_sel] = THEME_SELECT,
		[clr_sel_text] = THEME_SELECT_TEXT,
		[clr_line] = THEME_LINE,
		[clr_box] = THEME_RAISED,
		[clr_free] = THEME_PAPER,
		[clr_used] = 0x3f86f0,
		[clr_part1] = 0x3f86f0,
		[clr_part2] = 0x2fb344,
		[clr_part3] = 0xf08a24
	};

	return rgb[id];
}

enum {
	part_colors = 3
};

/** Kind of item in the list */
typedef enum {
	/** Caption of a section */
	nk_section,
	/** Physical disk */
	nk_disk,
	/** Volume or partition on a disk */
	nk_part,
	/** Mounted file system that is not on any of the disks */
	nk_mount
} node_kind_t;

/** Item in the list */
typedef struct {
	node_kind_t kind;
	char name[64];
	/** Service name of block device or empty string */
	char device[160];
	/** Service ID of disk, partition or mounted device */
	service_id_t svc_id;
	/** Service ID of the disk that the partition is on */
	service_id_t disk_id;
	/** Partition ID, valid if @c has_part_id is true */
	vbd_part_id_t part_id;
	int index;
	/** Position and size in bytes */
	uint64_t offset;
	uint64_t size;
	/** File system or contents of partition */
	char fs[32];
	vol_part_cnt_t pcnt;
	label_type_t ltype;
	label_pkind_t pkind;
	/** Partition is the entire disk, there is no partition table */
	bool whole;
	bool read_only;
	/** Mount point or empty string */
	char mp[128];
	/** Usage in bytes, valid if @c has_usage is true */
	bool has_usage;
	uint64_t used;
	uint64_t avail;
	uint64_t fs_size;
} node_t;

typedef enum {
	btn_erase,
	btn_add,
	btn_delete,
	btn_mount,
	btn_count
} button_id_t;

/** Operation */
typedef enum {
	op_erase,
	op_add,
	op_delete,
	op_mount,
	op_unmount
} op_t;

typedef struct {
	ui_t *ui;
	ui_window_t *window;
	ui_resource_t *res;
	gfx_context_t *gc;
	ui_control_t *ctl;
	ui_pbutton_t *btn[btn_count];
	gfx_color_t *color[clr_count];
	gfx_font_t *title_font;
	/** Application area */
	gfx_rect_t rect;

	fdisk_t *fdisk;
	node_t *nodes;
	size_t nnodes;
	size_t top;
	/** Selected item */
	size_t sel;
	char message[160];

	/** A dialog is open */
	bool dialog;
	op_t op;
	/** Item that the operation is about */
	node_t target;
	vol_fstype_t fstype;
	capa_spec_t capa;
	char label[VOL_LABEL_MAXLEN + 1];
	/**
	 * Operation is in progress. User input is ignored meanwhile, so that
	 * impatient clicks do not start something else once it finishes.
	 */
	bool busy;
} diskutil_t;

static void wnd_close(ui_window_t *, void *);
static void wnd_kbd(ui_window_t *, void *, kbd_event_t *);
static void wnd_theme(ui_window_t *, void *);

static ui_window_cb_t window_cb = {
	.close = wnd_close,
	.kbd = wnd_kbd,
	.theme = wnd_theme
};

static errno_t du_paint(void *);
static ui_evclaim_t du_pos_event(void *, pos_event_t *);

static ui_control_ops_t du_ctl_ops = {
	.paint = du_paint,
	.pos_event = du_pos_event
};

static void button_clicked(ui_pbutton_t *, void *);

static ui_pbutton_cb_t button_cb = {
	.clicked = button_clicked
};

static void size_ok(ui_prompt_dialog_t *, void *, const char *);
static void name_ok(ui_prompt_dialog_t *, void *, const char *);
static void prompt_close(ui_prompt_dialog_t *, void *);

static ui_prompt_dialog_cb_t size_cb = {
	.bok = size_ok,
	.bcancel = prompt_close,
	.close = prompt_close
};

static ui_prompt_dialog_cb_t name_cb = {
	.bok = name_ok,
	.bcancel = prompt_close,
	.close = prompt_close
};

static void fstype_ok(ui_select_dialog_t *, void *, void *);
static void fstype_close(ui_select_dialog_t *, void *);

static ui_select_dialog_cb_t fstype_cb = {
	.bok = fstype_ok,
	.bcancel = fstype_close,
	.close = fstype_close
};

static void confirm_button(ui_msg_dialog_t *, void *, unsigned);
static void confirm_close(ui_msg_dialog_t *, void *);

static ui_msg_dialog_cb_t confirm_cb = {
	.button = confirm_button,
	.close = confirm_close
};

/** File systems that can be created */
static const struct {
	vol_fstype_t fstype;
	const char *caption;
} fstypes[] = {
	{ fs_fat, "FAT" },
	{ fs_exfat, "ExFAT" },
	{ fs_ext4, "Ext4" },
	{ fs_minix, "MINIX" }
};

/*
 * Disks and volumes
 */

static node_t *add_node(diskutil_t *du, node_kind_t kind)
{
	node_t *nodes;

	nodes = realloc(du->nodes, (du->nnodes + 1) * sizeof(node_t));
	if (nodes == NULL)
		return NULL;

	du->nodes = nodes;
	memset(&nodes[du->nnodes], 0, sizeof(node_t));
	nodes[du->nnodes].kind = kind;
	return &nodes[du->nnodes++];
}

static void add_section(diskutil_t *du, const char *caption)
{
	node_t *node = add_node(du, nk_section);

	if (node != NULL)
		str_cpy(node->name, sizeof(node->name), caption);
}

static void get_device_name(service_id_t svc_id, char *buf, size_t size)
{
	char *name;

	if (svc_id != 0 && loc_service_get_name(svc_id, &name) == EOK) {
		str_cpy(buf, size, name);
		free(name);
	}
}

/** Find out how much space is used if the file system is mounted. */
static void get_usage(node_t *node)
{
	vfs_statfs_t st;

	node->has_usage = false;
	if (node->mp[0] == '\0' || vfs_statfs_path(node->mp, &st) != EOK ||
	    st.f_blocks == 0)
		return;

	node->has_usage = true;
	node->fs_size = st.f_blocks * st.f_bsize;
	node->avail = min(st.f_bfree * st.f_bsize, node->fs_size);
	node->used = node->fs_size - node->avail;
}

/** Add partitions of a disk. */
static void add_parts(diskutil_t *du, fdisk_dev_t *dev, size_t disk)
{
	/* The structure contains long buffers, keep it out of the stack */
	static vol_part_info_t vinfo;
	fdisk_part_t *part;
	char *fsname;

	for (part = fdisk_part_first(dev); part != NULL;
	    part = fdisk_part_next(part)) {
		bool known = part->svc_id != 0 &&
		    vol_part_info(du->fdisk->vol, part->svc_id, &vinfo) == EOK;

		if (dev->dinfo.ltype == lt_none && known &&
		    vinfo.pcnt == vpc_empty) {
			/* Nothing is on the disk */
			continue;
		}

		node_t *node = add_node(du, nk_part);
		if (node == NULL)
			return;

		node->svc_id = part->svc_id;
		node->disk_id = dev->sid;
		node->part_id = part->part_id;
		node->index = part->index;
		node->pkind = part->pkind;
		node->ltype = dev->dinfo.ltype;
		node->whole = dev->dinfo.ltype == lt_none;
		node->offset = part->block0 * dev->dinfo.block_size;
		node->size = part->nblocks * dev->dinfo.block_size;
		node->pcnt = vpc_unknown;
		str_cpy(node->fs, sizeof(node->fs),
		    part->pkind == lpk_extended ? "Extended" : "Unknown");
		get_device_name(part->svc_id, node->device,
		    sizeof(node->device));

		if (known) {
			node->pcnt = vinfo.pcnt;
			str_cpy(node->mp, sizeof(node->mp), vinfo.cur_mp);
			if (vol_pcnt_fs_format(vinfo.pcnt, vinfo.fstype,
			    &fsname) == EOK) {
				str_cpy(node->fs, sizeof(node->fs), fsname);
				free(fsname);
			}

			if (vinfo.pcnt == vpc_fs && vinfo.fstype == fs_cdfs) {
				node->read_only = true;
				du->nodes[disk].read_only = true;
			}
		}

		if (known && vinfo.label[0] != '\0') {
			str_cpy(node->name, sizeof(node->name), vinfo.label);
		} else if (node->whole) {
			str_cpy(node->name, sizeof(node->name), "Untitled");
		} else {
			snprintf(node->name, sizeof(node->name),
			    "Partition %d", node->index);
		}

		get_usage(node);
	}
}

/** Add mounted file systems that are not on the disks, such as RAM disk. */
static void add_mounts(diskutil_t *du)
{
	list_t mtab;
	bool first = true;

	list_initialize(&mtab);
	if (vfs_get_mtab_list(&mtab) != EOK)
		return;

	while (!list_empty(&mtab)) {
		mtab_ent_t *ent = list_get_instance(list_first(&mtab),
		    mtab_ent_t, link);
		bool known = false;

		for (size_t i = 0; i < du->nnodes; i++) {
			if (du->nodes[i].kind == nk_part &&
			    str_cmp(du->nodes[i].mp, ent->mp) == 0)
				known = true;
		}

		if (!known) {
			if (first)
				add_section(du, "System");
			first = false;

			node_t *node = add_node(du, nk_mount);
			if (node != NULL) {
				node->svc_id = ent->service_id;
				str_cpy(node->name, sizeof(node->name),
				    str_cmp(ent->mp, "/") == 0 ?
				    "HelenOS (/)" : ent->mp);
				str_cpy(node->mp, sizeof(node->mp), ent->mp);
				str_cpy(node->fs, sizeof(node->fs),
				    ent->fs_name);
				get_device_name(ent->service_id, node->device,
				    sizeof(node->device));
				get_usage(node);
				node->size = node->fs_size;
			}
		}

		list_remove(&ent->link);
		free(ent);
	}
}

/** Read list of disks and volumes again. */
static void scan(diskutil_t *du)
{
	fdisk_dev_list_t *devs;
	fdisk_dev_info_t *info;
	node_t old;
	unsigned n = 0;

	memset(&old, 0, sizeof(old));
	if (du->sel < du->nnodes)
		old = du->nodes[du->sel];

	free(du->nodes);
	du->nodes = NULL;
	du->nnodes = 0;
	add_section(du, "Disks");

	if (fdisk_dev_list_get(du->fdisk, &devs) == EOK) {
		for (info = fdisk_dev_first(devs); info != NULL;
		    info = fdisk_dev_next(info)) {
			service_id_t sid;
			fdisk_dev_t *dev;

			fdisk_dev_info_get_svcid(info, &sid);
			if (fdisk_dev_open(du->fdisk, sid, &dev) != EOK)
				continue;

			size_t disk = du->nnodes;
			node_t *node = add_node(du, nk_disk);
			if (node != NULL) {
				snprintf(node->name, sizeof(node->name),
				    "Disk %u", ++n);
				node->svc_id = sid;
				node->disk_id = sid;
				node->ltype = dev->dinfo.ltype;
				node->size = dev->dinfo.nblocks *
				    dev->dinfo.block_size;
				get_device_name(sid, node->device,
				    sizeof(node->device));
				add_parts(du, dev, disk);

				if (du->nodes[disk].read_only) {
					snprintf(du->nodes[disk].name,
					    sizeof(du->nodes[disk].name),
					    "CD-ROM");
					--n;
				}
			}

			fdisk_dev_close(dev);
		}
		fdisk_dev_list_free(devs);
	}

	if (du->nnodes == 1) {
		add_section(du, "    No disks found");
	}

	add_mounts(du);

	/* Keep the selection */
	du->sel = 1;
	for (size_t i = 0; i < du->nnodes; i++) {
		node_t *node = &du->nodes[i];

		if (node->kind == old.kind && node->svc_id == old.svc_id &&
		    node->part_id == old.part_id &&
		    (node->kind != nk_mount || str_cmp(node->mp, old.mp) == 0) &&
		    old.kind != nk_section)
			du->sel = i;
	}
	while (du->sel < du->nnodes && du->nodes[du->sel].kind == nk_section)
		++du->sel;
}

static node_t *selected(diskutil_t *du)
{
	return du->sel < du->nnodes ? &du->nodes[du->sel] : NULL;
}

/** Determine whether anything can be written to the disk or partition. */
static bool is_writable(node_t *node)
{
	return node != NULL && !node->read_only &&
	    (node->kind == nk_disk || node->kind == nk_part);
}

static bool is_enabled(diskutil_t *du, button_id_t id)
{
	node_t *node = selected(du);

	if (du->busy)
		return false;

	switch (id) {
	case btn_erase:
		return is_writable(node) && (node->kind == nk_disk ||
		    (node->svc_id != 0 && node->pkind != lpk_extended));
	case btn_add:
		return is_writable(node) && node->ltype != lt_none;
	case btn_delete:
		return is_writable(node) && node->kind == nk_part &&
		    !node->whole;
	case btn_mount:
		return node != NULL && node->kind == nk_part &&
		    (node->mp[0] != '\0' || node->pcnt == vpc_fs);
	default:
		return false;
	}
}

/*
 * Painting
 */

/** Fill rectangle given by coordinates relative to application area. */
static void fill(diskutil_t *du, color_id_t color, gfx_coord_t x,
    gfx_coord_t y, gfx_coord_t w, gfx_coord_t h)
{
	gfx_rect_t rect;

	if (w <= 0 || h <= 0)
		return;

	rect.p0.x = du->rect.p0.x + x;
	rect.p0.y = du->rect.p0.y + y;
	rect.p1.x = rect.p0.x + w;
	rect.p1.y = rect.p0.y + h;

	(void) gfx_set_color(du->gc, du->color[color]);
	(void) gfx_fill_rect(du->gc, &rect);
}

/** Draw text vertically centered around y. */
static void text_font(diskutil_t *du, gfx_font_t *font, color_id_t color,
    gfx_coord_t x, gfx_coord_t y, gfx_coord_t width, gfx_halign_t halign,
    const char *str)
{
	gfx_text_fmt_t fmt;
	gfx_coord2_t pos;

	gfx_text_fmt_init(&fmt);
	fmt.font = font;
	fmt.color = du->color[color];
	fmt.halign = halign;
	fmt.valign = gfx_valign_center;
	fmt.abbreviate = gfx_abbrev_end;
	fmt.width = width;

	pos.x = du->rect.p0.x + x;
	pos.y = du->rect.p0.y + y;
	(void) gfx_puttext(&pos, &fmt, str);
}

static void text(diskutil_t *du, color_id_t color, gfx_coord_t x,
    gfx_coord_t y, gfx_coord_t width, gfx_halign_t halign, const char *str)
{
	text_font(du, ui_resource_get_font(du->res), color, x, y, width,
	    halign, str);
}

static void format_size(uint64_t size, char *buf, size_t bsize)
{
	capa_blocks_format_buf(size, 1, buf, bsize);
}

/** Draw box with round corners. */
static void box(diskutil_t *du, color_id_t bg, color_id_t color,
    color_id_t border, int radius, gfx_coord_t x, gfx_coord_t y,
    gfx_coord_t w, gfx_coord_t h)
{
	const ui_round_box_t look = {
		.radius = radius,
		.background = color_rgb(bg),
		.top = color_rgb(color),
		.bottom = color_rgb(color),
		.border = color_rgb(border)
	};
	gfx_rect_t rect;

	rect.p0.x = du->rect.p0.x + x;
	rect.p0.y = du->rect.p0.y + y;
	rect.p1.x = rect.p0.x + w;
	rect.p1.y = rect.p0.y + h;
	(void) ui_paint_round_box(du->gc, &rect, &look);
}

/** Draw part of the bar that shows how the space is used.
 *
 * @param x0 Start relative to the inside of the bar
 * @param x1 End
 */
static void paint_bar_part(diskutil_t *du, color_id_t color, gfx_coord_t x0,
    gfx_coord_t x1)
{
	const gfx_coord_t radius = 4;
	gfx_coord_t w = x1 - x0;

	/* Only the ends of the bar are round */
	if (x0 < radius && w > 2 * radius) {
		box(du, clr_face, color, color, radius, pane_x, bar_y,
		    2 * radius + 2, bar_h);
		fill(du, color, pane_x + radius + 1, bar_y, w - radius, bar_h);
	} else {
		fill(du, color, pane_x + 1 + x0, bar_y, w, bar_h);
	}

	if (x1 > pane_w - 2 - radius && w > 2 * radius) {
		box(du, clr_face, color, color, radius, pane_x + pane_w -
		    2 * radius - 2, bar_y, 2 * radius + 2, bar_h);
		fill(du, color, pane_x + pane_w - 2 * radius - 2, bar_y,
		    radius, bar_h);
	}
}

/** Icons are drawn in a space of 46 x 40 units */
typedef enum {
	icon_drive,
	icon_disc,
	icon_folder
} icon_t;

typedef struct {
	vgfx_context_t *ctx;
	vgfx_path_t *path;
} drawing_t;

/** Fill the path with colors from top to bottom and start a new one. */
static void draw_fill(drawing_t *d, int y0, int y1, vgfx_color_t top,
    vgfx_color_t bottom)
{
	vgfx_paint_t paint;

	vgfx_paint_linear_init(&paint, 0, VGFX_FIX(y0), 0, VGFX_FIX(y1));
	(void) vgfx_paint_add_stop(&paint, 0, top);
	(void) vgfx_paint_add_stop(&paint, vgfx_fix_one, bottom);
	(void) vgfx_set_fill_paint(d->ctx, &paint);
	(void) vgfx_fill(d->ctx, d->path, vgfx_fill_even_odd);
}

static void draw_line(drawing_t *d, vgfx_color_t color)
{
	vgfx_set_stroke_color(d->ctx, color);
	(void) vgfx_stroke(d->ctx, d->path);
	vgfx_path_clear(d->path);
}

static void draw_drive(drawing_t *d)
{
	static const vgfx_point_t top[4] = {
		{ VGFX_FIX(9), VGFX_FIX(3) }, { VGFX_FIX(37), VGFX_FIX(3) },
		{ VGFX_FIX(44), VGFX_FIX(23) }, { VGFX_FIX(2), VGFX_FIX(23) }
	};

	(void) vgfx_path_polygon(d->path, top, 4);
	draw_fill(d, 3, 23, 0xfff2f3f5, 0xffb9bdc6);
	draw_line(d, 0xff6b7079);
	(void) vgfx_path_round_rect(d->path, VGFX_FIX(2), VGFX_FIX(22),
	    VGFX_FIX(42), VGFX_FIX(14), VGFX_FIX(3));
	draw_fill(d, 22, 36, 0xff7d838e, 0xff4a4f59);
	draw_line(d, 0xff43474f);
	(void) vgfx_path_ellipse(d->path, VGFX_FIX(36), VGFX_FIX(29),
	    VGFX_FIX(3), VGFX_FIX(3));
	draw_fill(d, 26, 32, 0xff9cf27a, 0xff3fc21e);
	vgfx_path_clear(d->path);
}

static void draw_disc(drawing_t *d)
{
	(void) vgfx_path_ellipse(d->path, VGFX_FIX(23), VGFX_FIX(20),
	    VGFX_FIX(17), VGFX_FIX(17));
	(void) vgfx_path_ellipse(d->path, VGFX_FIX(23), VGFX_FIX(20),
	    VGFX_FIX(4), VGFX_FIX(4));
	draw_fill(d, 3, 37, 0xfffbfbfc, 0xffbfc4cd);
	draw_line(d, 0xff7a808b);
	(void) vgfx_path_ellipse(d->path, VGFX_FIX(23), VGFX_FIX(20),
	    VGFX_FIX(8), VGFX_FIX(8));
	draw_line(d, 0xffa7adb8);
}

static void draw_folder(drawing_t *d)
{
	(void) vgfx_path_round_rect(d->path, VGFX_FIX(4), VGFX_FIX(5),
	    VGFX_FIX(18), VGFX_FIX(14), VGFX_FIX(3));
	draw_fill(d, 5, 19, 0xff6b7280, 0xff6b7280);
	vgfx_path_clear(d->path);
	(void) vgfx_path_round_rect(d->path, VGFX_FIX(4), VGFX_FIX(10),
	    VGFX_FIX(38), VGFX_FIX(25), VGFX_FIX(3));
	draw_fill(d, 10, 35, 0xff8b93a1, 0xff636a78);
	vgfx_path_clear(d->path);
}

/** Draw icon.
 *
 * @param bg Color that is behind the icon
 */
static void paint_icon(diskutil_t *du, icon_t icon, color_id_t bg,
    gfx_coord_t x, gfx_coord_t y, gfx_coord_t w, gfx_coord_t h)
{
	vgfx_canvas_t *canvas;
	gfx_rect_t rect;
	drawing_t d;

	rect.p0.x = du->rect.p0.x + x;
	rect.p0.y = du->rect.p0.y + y;
	rect.p1.x = rect.p0.x + w;
	rect.p1.y = rect.p0.y + h;
	if (vgfx_canvas_create(du->gc, &rect, vgfx_fix_one, &canvas) != EOK)
		return;

	if (vgfx_path_create(&d.path) == EOK) {
		d.ctx = vgfx_canvas_context(canvas);
		(void) vgfx_path_rect(d.path, 0, 0, VGFX_FIX(w), VGFX_FIX(h));
		vgfx_set_fill_color(d.ctx, 0xff000000 | color_rgb(bg));
		(void) vgfx_fill(d.ctx, d.path, vgfx_fill_nonzero);
		vgfx_path_clear(d.path);
		vgfx_scale(d.ctx, VGFX_FIX(w) / 46, VGFX_FIX(h) / 40);

		if (icon == icon_drive)
			draw_drive(&d);
		else if (icon == icon_disc)
			draw_disc(&d);
		else
			draw_folder(&d);

		(void) vgfx_canvas_render(canvas, NULL);
		vgfx_path_destroy(d.path);
	}

	vgfx_canvas_destroy(canvas);
}

static color_id_t part_color(size_t i)
{
	return clr_part1 + i % part_colors;
}

static void paint_side(diskutil_t *du)
{
	char buf[CAPA_BLOCKS_BUFSIZE];
	size_t nparts = 0;

	fill(du, clr_side, 0, 0, side_w, app_height);
	fill(du, clr_line, side_w, 0, 1, app_height);

	for (size_t i = 0; i < du->nnodes; i++) {
		node_t *node = &du->nodes[i];
		gfx_coord_t y = list_y + ((gfx_coord_t) i -
		    (gfx_coord_t) du->top) * row_h;
		gfx_coord_t cy = y + row_h / 2;
		color_id_t fg = clr_text;
		gfx_coord_t x = 10;

		if (node->kind == nk_disk)
			nparts = 0;
		if (node->kind == nk_part)
			++nparts;
		if (i < du->top || i >= du->top + rows)
			continue;

		if (node->kind == nk_section) {
			text(du, clr_dim, x, cy + 1, side_w - 20,
			    gfx_halign_left, node->name);
			continue;
		}

		if (i == du->sel) {
			box(du, clr_side, clr_sel, clr_sel, 4, 5, y, side_w - 10,
			    row_h);
			fg = clr_sel_text;
		}

		if (node->kind == nk_disk) {
			paint_icon(du, node->read_only ? icon_disc : icon_drive,
			    i == du->sel ? clr_sel : clr_side, x + 2, cy - 8, 18,
			    16);
			x += 26;
		} else if (node->kind == nk_part) {
			x += 26;
			box(du, i == du->sel ? clr_sel : clr_side,
			    part_color(nparts - 1), i == du->sel ?
			    clr_sel_text : part_color(nparts - 1), 2, x, cy - 6,
			    12, 12);
			x += 17;
		} else {
			paint_icon(du, icon_folder, i == du->sel ? clr_sel :
			    clr_side, x + 2, cy - 8, 18, 16);
			x += 26;
		}

		buf[0] = '\0';
		if (node->size > 0)
			format_size(node->size, buf, sizeof(buf));
		text(du, fg, x, cy, side_w - 82 - x, gfx_halign_left,
		    node->name);
		text(du, fg == clr_text ? clr_dim : fg, side_w - 12, cy, 72,
		    gfx_halign_right, buf);
	}
}

/** Paint one item of the legend. */
static gfx_coord_t paint_legend(diskutil_t *du, gfx_coord_t x,
    color_id_t color, const char *caption, uint64_t size)
{
	char buf[CAPA_BLOCKS_BUFSIZE];
	gfx_coord_t y = bar_y + bar_h + 14;

	format_size(size, buf, sizeof(buf));
	box(du, clr_face, color, color == clr_free ? clr_line : color, 2, x,
	    y - 6, 12, 12);
	text(du, clr_text, x + 16, y, 118, gfx_halign_left, caption);
	text(du, clr_dim, x + 16, y + 16, 118, gfx_halign_left, buf);
	return x + 145;
}

/** Paint how partitions are laid out on the disk. */
static void paint_disk_bar(diskutil_t *du, node_t *disk)
{
	gfx_coord_t lx = pane_x;
	uint64_t used = 0;
	size_t n = 0;

	for (size_t i = du->sel + 1; i < du->nnodes &&
	    du->nodes[i].kind == nk_part; i++) {
		node_t *part = &du->nodes[i];
		color_id_t color = part_color(n++);
		gfx_coord_t x0;
		gfx_coord_t x1;

		/* Logical partitions are inside of the extended one */
		if (part->pkind != lpk_logical)
			used += part->size;
		if (disk->size == 0)
			continue;

		x0 = part->offset * (pane_w - 2) / disk->size;
		x1 = (part->offset + part->size) * (pane_w - 2) / disk->size;
		x1 = max(min(x1, pane_w - 2), x0 + 2);
		paint_bar_part(du, color, x0, x1);

		/* There is space for two of them and for free space */
		if (n <= 2)
			lx = paint_legend(du, lx, color, part->name,
			    part->size);
	}

	(void) paint_legend(du, lx, clr_free, "Not partitioned",
	    disk->size > used ? disk->size - used : 0);
}

static void paint_info(diskutil_t *du, int cell, const char *caption,
    const char *value)
{
	const gfx_coord_t w = pane_w / 2;
	gfx_coord_t x = pane_x + 10 + (cell % 2) * w;
	gfx_coord_t y = info_y + 6 + (cell / 2) * info_row_h + info_row_h / 2;

	/* Wide cells */
	gfx_coord_t vw = cell >= 6 ? pane_w - 120 : w - 100;
	gfx_coord_t x1 = cell >= 6 ? pane_x + pane_w - 10 : x + w - 20;

	if (cell >= 6) {
		x = pane_x + 10;
		y = info_y + 6 + (cell - 3) * info_row_h + info_row_h / 2;
	}

	text(du, clr_dim, x, y, 100, gfx_halign_left, caption);
	text(du, clr_text, x1, y, vw, gfx_halign_right, value);
	if (cell < 7) {
		fill(du, clr_line, x, y + info_row_h / 2 - 1, x1 - x, 1);
	}
}

static void paint_details(diskutil_t *du)
{
	node_t *node = selected(du);
	char buf[CAPA_BLOCKS_BUFSIZE];
	char sub[80];
	char *ltype = NULL;
	const char *scheme = "None";

	fill(du, clr_face, side_w + 1, 0, app_width - side_w - 1, btn_y - 4);
	fill(du, clr_face, side_w + 1, btn_y + btn_h + 4, app_width - side_w -
	    1, app_height - btn_y - btn_h - 4);

	if (node == NULL) {
		if (du->busy) {
			text(du, clr_dim, pane_x + pane_w / 2, btn_y / 2,
			    pane_w, gfx_halign_center, "Reading disks...");
		}
		return;
	}

	if (node->ltype != lt_none && label_type_format(node->ltype,
	    &ltype) == EOK)
		scheme = ltype;

	switch (node->kind) {
	case nk_disk:
		if (node->read_only) {
			str_cpy(sub, sizeof(sub), "Read-only medium");
		} else if (node->ltype != lt_none) {
			snprintf(sub, sizeof(sub), "Disk with %s partition "
			    "table", scheme);
		} else if (du->sel + 1 < du->nnodes &&
		    du->nodes[du->sel + 1].kind == nk_part) {
			str_cpy(sub, sizeof(sub), "Disk without partitions");
		} else {
			str_cpy(sub, sizeof(sub), "Empty disk. Use Erase to "
			    "start using it.");
		}
		break;
	case nk_part:
		if (node->pcnt == vpc_unknown && node->pkind != lpk_extended) {
			str_cpy(sub, sizeof(sub), "Contents were not recognized");
			break;
		}
		snprintf(sub, sizeof(sub), "%s volume, %s", node->fs,
		    node->mp[0] != '\0' ? "mounted" : "not mounted");
		break;
	default:
		snprintf(sub, sizeof(sub), "Part of the running system");
		break;
	}

	paint_icon(du, node->kind == nk_mount ? icon_folder :
	    node->read_only ? icon_disc : icon_drive, clr_face, pane_x, 16, 46,
	    40);
	text_font(du, du->title_font, clr_text, pane_x + 56, 28, pane_w - 160,
	    gfx_halign_left, node->name);
	text(du, clr_dim, pane_x + 56, 50, pane_w - 160, gfx_halign_left, sub);

	/* Size */
	if (node->size > 0) {
		format_size(node->size, buf, sizeof(buf));
		box(du, clr_face, clr_box, clr_line, 4, pane_x + pane_w - 90, 20,
		    90, 30);
		text(du, clr_text, pane_x + pane_w - 45, 35, 84,
		    gfx_halign_center, buf);
	}

	/* Usage */
	box(du, clr_face, clr_free, clr_line, 4, pane_x, bar_y, pane_w, bar_h);
	if (node->kind == nk_disk) {
		paint_disk_bar(du, node);
	} else if (node->has_usage) {
		gfx_coord_t w = node->used * (pane_w - 2) / node->fs_size;

		if (w == 0 && node->used > 0)
			w = 1;
		paint_bar_part(du, clr_used, 0, w);
		(void) paint_legend(du, paint_legend(du, pane_x, clr_used,
		    "Used", node->used), clr_free, "Free", node->avail);
	} else {
		text(du, clr_dim, pane_x + pane_w / 2, bar_y + bar_h / 2,
		    pane_w - 20, gfx_halign_center, node->pcnt == vpc_unknown &&
		    node->kind == nk_part ?
		    "It may contain data, e.g. Ext4 that was not unmounted" :
		    node->mp[0] == '\0' ?
		    "Mount the volume to see how much space is used" :
		    "This file system does not tell how much space is used");
	}

	/* Table */
	box(du, clr_face, clr_box, clr_line, 5, pane_x, info_y, pane_w,
	    5 * info_row_h + 12);

	paint_info(du, 0, "Type", node->kind == nk_disk ? "Disk" :
	    node->kind == nk_mount || node->whole ? "Volume" :
	    node->pkind == lpk_logical ? "Logical partition" :
	    node->pkind == lpk_extended ? "Extended partition" : "Partition");
	paint_info(du, 1, "Partitions", node->kind == nk_mount ? "-" : scheme);
	paint_info(du, 2, "File system", node->fs[0] != '\0' ? node->fs : "-");

	str_cpy(buf, sizeof(buf), "-");
	if (node->has_usage)
		format_size(node->fs_size, buf, sizeof(buf));
	else if (node->size > 0)
		format_size(node->size, buf, sizeof(buf));
	paint_info(du, 3, "Capacity", buf);

	str_cpy(buf, sizeof(buf), "-");
	if (node->has_usage)
		format_size(node->used, buf, sizeof(buf));
	paint_info(du, 4, "Used", buf);

	str_cpy(buf, sizeof(buf), "-");
	if (node->has_usage)
		format_size(node->avail, buf, sizeof(buf));
	paint_info(du, 5, "Available", buf);

	paint_info(du, 6, "Mounted at", node->mp[0] != '\0' ? node->mp : "-");
	paint_info(du, 7, "Device", node->device[0] != '\0' ? node->device :
	    "-");

	text(du, clr_text, pane_x, app_height - 20, pane_w, gfx_halign_left,
	    du->message);
	free(ltype);
}

/** Paint button. The ones that cannot be used are gray. */
static void paint_buttons(diskutil_t *du)
{
	static const char *captions[btn_count] = {
		"Erase...", "Add Partition...", "Delete...", "Mount"
	};
	node_t *node = selected(du);

	for (int i = 0; i < btn_count; i++) {
		const gfx_coord_t x = pane_x + i * (btn_w + 9);
		const char *caption = captions[i];

		if (i == btn_mount && node != NULL && node->kind == nk_part &&
		    node->mp[0] != '\0')
			caption = "Unmount";

		if (is_enabled(du, i)) {
			fill(du, clr_face, x, btn_y, btn_w, btn_h);
			(void) ui_pbutton_set_caption(du->btn[i], caption);
			(void) ui_pbutton_paint(du->btn[i]);
		} else {
			box(du, clr_face, clr_face, clr_line, 4, x, btn_y,
			    btn_w, btn_h);
			text(du, clr_line, x + btn_w / 2, btn_y + btn_h / 2,
			    btn_w - 8, gfx_halign_center, caption);
		}
	}
}

static errno_t du_paint(void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;
	errno_t rc;

	ui_window_begin_paint(du->window);
	paint_side(du);
	fill(du, clr_face, side_w + 1, 0, app_width - side_w - 1, app_height);
	paint_details(du);
	paint_buttons(du);
	rc = gfx_update(du->gc);
	ui_window_end_paint(du->window);
	return rc;
}

static void set_message(diskutil_t *du, const char *msg)
{
	str_cpy(du->message, sizeof(du->message), msg);
	(void) du_paint(du);
}

/*
 * Operations
 */

/** Show result of an operation. */
static void finish(diskutil_t *du, errno_t rc, const char *done)
{
	char buf[sizeof(du->message)];

	scan(du);
	if (rc == EOK)
		str_cpy(buf, sizeof(buf), done);
	else
		snprintf(buf, sizeof(buf), "Failed: %s", str_error(rc));
	set_message(du, buf);
}

/** Unmount volume if it is mounted. */
static errno_t unmount_part(diskutil_t *du, service_id_t svc_id)
{
	static vol_part_info_t vinfo;
	errno_t rc;

	rc = vol_part_info(du->fdisk->vol, svc_id, &vinfo);
	if (rc != EOK || vinfo.cur_mp[0] == '\0')
		return rc;

	return vol_part_eject(du->fdisk->vol, svc_id, vef_none);
}

/** Create partition and file system on it. */
static errno_t create_part(diskutil_t *du, fdisk_dev_t *dev, const char *label)
{
	fdisk_label_info_t linfo;
	fdisk_part_spec_t spec;
	errno_t rc;

	rc = fdisk_label_get_info(dev, &linfo);
	if (rc != EOK)
		return rc;

	fdisk_pspec_init(&spec);
	spec.capacity = du->capa;
	spec.pkind = (linfo.flags & lf_can_create_pri) != 0 ? lpk_primary :
	    lpk_logical;
	spec.fstype = du->fstype;
	spec.label = label;
	spec.mountp = "Auto";
	return fdisk_part_create(dev, &spec, NULL);
}

/** Replace everything on a disk with a single partition. */
static errno_t erase_disk(diskutil_t *du, const char *label)
{
	fdisk_dev_t *dev;
	fdisk_dev_flags_t flags;
	fdisk_part_t *part;
	errno_t rc;

	rc = fdisk_dev_open(du->fdisk, du->target.disk_id, &dev);
	if (rc != EOK)
		return rc;

	fdisk_dev_get_flags(dev, &flags);
	if ((flags & fdf_can_delete_label) != 0) {
		rc = fdisk_label_destroy(dev);
	} else if ((flags & fdf_can_erase_dev) != 0) {
		part = fdisk_part_first(dev);
		if (part != NULL && part->svc_id != 0)
			rc = unmount_part(du, part->svc_id);
		if (rc == EOK)
			rc = fdisk_dev_erase(dev);
	}

	if (rc == EOK)
		rc = fdisk_label_create(dev, LT_DEFAULT);
	if (rc == EOK)
		rc = fdisk_part_get_max_avail(dev, spc_pri, &du->capa);
	if (rc == EOK)
		rc = create_part(du, dev, label);

	fdisk_dev_close(dev);
	return rc;
}

static errno_t add_part(diskutil_t *du, const char *label)
{
	fdisk_dev_t *dev;
	errno_t rc;

	rc = fdisk_dev_open(du->fdisk, du->target.disk_id, &dev);
	if (rc != EOK)
		return rc;

	rc = create_part(du, dev, label);
	fdisk_dev_close(dev);
	return rc;
}

static errno_t delete_part(diskutil_t *du)
{
	fdisk_dev_t *dev;
	fdisk_part_t *part;
	errno_t rc;

	rc = fdisk_dev_open(du->fdisk, du->target.disk_id, &dev);
	if (rc != EOK)
		return rc;

	rc = ENOENT;
	for (part = fdisk_part_first(dev); part != NULL;
	    part = fdisk_part_next(part)) {
		if (part->part_id == du->target.part_id) {
			rc = fdisk_part_destroy(part);
			break;
		}
	}

	fdisk_dev_close(dev);
	return rc;
}

/** Create new file system in an existing partition. */
static errno_t erase_part(diskutil_t *du, const char *label)
{
	errno_t rc;

	rc = unmount_part(du, du->target.svc_id);
	if (rc != EOK)
		return rc;

	return vol_part_mkfs(du->fdisk->vol, du->target.svc_id, du->fstype,
	    label, "Auto");
}

/** Fibril that performs an operation.
 *
 * Writing to a disk can take many seconds. The window has to respond
 * in the meantime.
 */
static errno_t work_fibril(void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;
	const char *done = "";
	errno_t rc = EOK;

	switch (du->op) {
	case op_erase:
		if (du->target.kind == nk_disk)
			rc = erase_disk(du, du->label);
		else
			rc = erase_part(du, du->label);
		done = "Done, the volume is ready to be used.";
		break;
	case op_add:
		rc = add_part(du, du->label);
		done = "Partition was created.";
		break;
	case op_delete:
		rc = delete_part(du);
		done = "Partition was deleted.";
		break;
	case op_mount:
		rc = vol_part_insert(du->fdisk->vol, du->target.svc_id);
		done = "Volume was mounted.";
		break;
	case op_unmount:
		rc = vol_part_eject(du->fdisk->vol, du->target.svc_id,
		    vef_none);
		done = "Volume was unmounted.";
		break;
	}

	ui_lock(du->ui);
	du->busy = false;
	finish(du, rc, done);

	node_t *node = selected(du);
	if (rc == EOK && du->op == op_mount && node != NULL &&
	    node->mp[0] == '\0') {
		set_message(du, "Volume was not mounted. Volumes without a "
		    "name cannot be mounted.");
	}
	ui_unlock(du->ui);
	return EOK;
}

/** Start performing an operation. */
static void start_work(diskutil_t *du)
{
	fid_t fid;

	fid = fibril_create(work_fibril, du);
	if (fid == 0) {
		set_message(du, "Out of memory.");
		return;
	}

	du->busy = true;
	set_message(du, "Working, this can take a while...");
	fibril_add_ready(fid);
}

/*
 * Dialogs
 */

static void ask_fstype(diskutil_t *du)
{
	ui_select_dialog_params_t params;
	ui_select_dialog_t *dialog;
	ui_list_entry_attr_t attr;

	ui_select_dialog_params_init(&params);
	params.caption = du->op == op_add ? "Add Partition" : "Erase";
	params.prompt = "Choose file system:";

	if (ui_select_dialog_create(du->ui, &params, &dialog) != EOK)
		return;

	for (size_t i = 0; i < sizeof(fstypes) / sizeof(fstypes[0]); i++) {
		ui_list_entry_attr_init(&attr);
		attr.caption = fstypes[i].caption;
		attr.arg = (void *) &fstypes[i];
		(void) ui_select_dialog_append(dialog, &attr);
	}

	ui_select_dialog_set_cb(dialog, &fstype_cb, du);
	(void) ui_select_dialog_paint(dialog);
	du->dialog = true;
}

static void fstype_close(ui_select_dialog_t *dialog, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;

	du->dialog = false;
	ui_select_dialog_destroy(dialog);
}

static void ask_text(diskutil_t *du, const char *prompt, const char *itext,
    ui_prompt_dialog_cb_t *cb)
{
	ui_prompt_dialog_params_t params;
	ui_prompt_dialog_t *dialog;

	ui_prompt_dialog_params_init(&params);
	params.caption = du->op == op_add ? "Add Partition" : "Erase";
	params.prompt = prompt;
	params.itext = itext;

	if (ui_prompt_dialog_create(du->ui, &params, &dialog) != EOK)
		return;

	ui_prompt_dialog_set_cb(dialog, cb, du);
	du->dialog = true;
}

static void prompt_close(ui_prompt_dialog_t *dialog, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;

	du->dialog = false;
	ui_prompt_dialog_destroy(dialog);
}

static void fstype_ok(ui_select_dialog_t *dialog, void *arg, void *earg)
{
	diskutil_t *du = (diskutil_t *) arg;

	fstype_close(dialog, arg);
	if (earg == NULL)
		return;

	for (size_t i = 0; i < sizeof(fstypes) / sizeof(fstypes[0]); i++) {
		if (earg == (void *) &fstypes[i])
			du->fstype = fstypes[i].fstype;
	}

	ask_text(du, "Name of the volume:", "DATA", &name_cb);
}

static void size_ok(ui_prompt_dialog_t *dialog, void *arg, const char *str)
{
	diskutil_t *du = (diskutil_t *) arg;
	errno_t rc;

	rc = capa_parse(str, &du->capa);
	prompt_close(dialog, arg);

	if (rc != EOK) {
		set_message(du, "Size was not understood. Enter it for example "
		    "as 20 MB.");
		return;
	}

	ask_fstype(du);
}

static void name_ok(ui_prompt_dialog_t *dialog, void *arg, const char *str)
{
	diskutil_t *du = (diskutil_t *) arg;

	str_cpy(du->label, sizeof(du->label), str);
	prompt_close(dialog, arg);
	start_work(du);
}

/** Ask before anything is lost. */
static void confirm(diskutil_t *du)
{
	ui_msg_dialog_params_t params;
	ui_msg_dialog_t *dialog;
	char buf[160];

	/* The dialog is not wide, long names would not fit */
	snprintf(buf, sizeof(buf), "%s %.20s? All data on it will be lost.",
	    du->op == op_delete ? "Delete" : "Erase", du->target.name);

	ui_msg_dialog_params_init(&params);
	params.caption = du->op == op_delete ? "Delete Partition" : "Erase";
	params.text = buf;
	params.choice = umdc_ok_cancel;
	params.flags = umdf_center;

	if (ui_msg_dialog_create(du->ui, &params, &dialog) != EOK)
		return;

	ui_msg_dialog_set_cb(dialog, &confirm_cb, du);
	du->dialog = true;
}

static void confirm_close(ui_msg_dialog_t *dialog, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;

	du->dialog = false;
	ui_msg_dialog_destroy(dialog);
}

static void confirm_button(ui_msg_dialog_t *dialog, void *arg, unsigned bnum)
{
	diskutil_t *du = (diskutil_t *) arg;

	confirm_close(dialog, arg);
	if (bnum != 0)
		return;

	if (du->op == op_erase) {
		ask_fstype(du);
		return;
	}

	start_work(du);
}

/** Ask for size of new partition. */
static void start_add(diskutil_t *du)
{
	fdisk_dev_t *dev;
	fdisk_label_info_t linfo;
	capa_spec_t capa;
	char *str = NULL;
	errno_t rc;

	rc = fdisk_dev_open(du->fdisk, du->target.disk_id, &dev);
	if (rc != EOK) {
		finish(du, rc, "");
		return;
	}

	rc = fdisk_label_get_info(dev, &linfo);
	if (rc == EOK && (linfo.flags & (lf_can_create_pri |
	    lf_can_create_log)) == 0)
		rc = ENOSPC;
	if (rc == EOK) {
		rc = fdisk_part_get_max_avail(dev, (linfo.flags &
		    lf_can_create_pri) != 0 ? spc_pri : spc_log, &capa);
	}
	fdisk_dev_close(dev);

	if (rc == EOK) {
		capa_simplify(&capa);
		rc = capa_format(&capa, &str);
	}

	if (rc != EOK) {
		set_message(du, "There is no space for another partition.");
		return;
	}

	ask_text(du, "Size of the partition:", str, &size_cb);
	free(str);
}

static void button_clicked(ui_pbutton_t *button, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;
	node_t *node = selected(du);
	int id;

	for (id = 0; id < btn_count; id++) {
		if (du->btn[id] == button)
			break;
	}

	if (du->dialog || id == btn_count || !is_enabled(du, id)) {
		(void) du_paint(du);
		return;
	}

	du->message[0] = '\0';
	du->target = *node;

	switch (id) {
	case btn_erase:
		du->op = op_erase;
		confirm(du);
		break;
	case btn_add:
		du->op = op_add;
		start_add(du);
		break;
	case btn_delete:
		du->op = op_delete;
		confirm(du);
		break;
	case btn_mount:
		du->op = node->mp[0] != '\0' ? op_unmount : op_mount;
		start_work(du);
		break;
	default:
		break;
	}
}

/*
 * Window
 */

static void select_node(diskutil_t *du, size_t i)
{
	if (du->busy || i >= du->nnodes || du->nodes[i].kind == nk_section)
		return;

	du->sel = i;
	if (i < du->top)
		du->top = i;
	if (i >= du->top + rows)
		du->top = i - rows + 1;
	du->message[0] = '\0';
	(void) du_paint(du);
}

static ui_evclaim_t du_pos_event(void *arg, pos_event_t *event)
{
	diskutil_t *du = (diskutil_t *) arg;
	gfx_coord_t x = event->hpos - du->rect.p0.x;
	gfx_coord_t y = event->vpos - du->rect.p0.y - list_y;

	/* Gray buttons cannot be pressed */
	if (event->type == POS_PRESS) {
		for (int i = 0; i < btn_count; i++) {
			gfx_coord_t bx = pane_x + i * (btn_w + 9);

			if (x >= bx && x < bx + btn_w &&
			    y + list_y >= btn_y && y + list_y < btn_y + btn_h &&
			    !is_enabled(du, i))
				return ui_claimed;
		}
	}

	if (event->type != POS_PRESS || x < 0 || x >= side_w || y < 0)
		return ui_unclaimed;

	if (y / row_h < rows)
		select_node(du, du->top + y / row_h);
	return ui_claimed;
}

static void wnd_close(ui_window_t *window, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;
	ui_quit(du->ui);
}

static void wnd_theme(ui_window_t *window, void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;

	for (int i = 0; i < clr_count; i++)
		ui_color_set(du->color[i], color_rgb(i));
}

static void wnd_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	diskutil_t *du = (diskutil_t *) arg;
	size_t i = du->sel;

	if (event->type == KEY_PRESS &&
	    (event->mods & (KM_CTRL | KM_ALT | KM_SHIFT)) == 0) {
		switch (event->key) {
		case KC_UP:
			while (i-- > 0) {
				if (du->nodes[i].kind != nk_section) {
					select_node(du, i);
					break;
				}
			}
			return;
		case KC_DOWN:
			while (++i < du->nnodes) {
				if (du->nodes[i].kind != nk_section) {
					select_node(du, i);
					break;
				}
			}
			return;
		case KC_F5:
			if (du->busy)
				return;
			scan(du);
			(void) du_paint(du);
			return;
		default:
			break;
		}
	}

	if (event->type == KEY_PRESS && event->key == KC_Q &&
	    (event->mods & KM_CTRL) != 0) {
		ui_quit(du->ui);
		return;
	}

	ui_window_def_kbd(window, event);
}

/** Fibril that keeps the usage up to date. */
static errno_t refresh_fibril(void *arg)
{
	diskutil_t *du = (diskutil_t *) arg;
	diskutil_t *tmp;

	/*
	 * Reading disks for the first time can take seconds. The window is
	 * already shown, so make the list aside without blocking it.
	 */
	tmp = malloc(sizeof(diskutil_t));
	ui_lock(du->ui);
	if (tmp != NULL) {
		*tmp = *du;
		ui_unlock(du->ui);
		scan(tmp);
		ui_lock(du->ui);
		du->nodes = tmp->nodes;
		du->nnodes = tmp->nnodes;
		du->sel = tmp->sel;
		du->top = tmp->top;
		free(tmp);
	} else {
		scan(du);
	}

	du->busy = false;
	(void) du_paint(du);
	ui_unlock(du->ui);

	while (true) {
		fibril_usleep(refresh_period);

		ui_lock(du->ui);
		node_t *node = selected(du);
		if (!du->busy && node != NULL && node->kind != nk_disk) {
			uint64_t used = node->used;

			get_usage(node);
			if (node->used != used)
				(void) du_paint(du);
		}
		ui_unlock(du->ui);
	}

	return EOK;
}

/** Provide glyphs of the title font. */
static errno_t title_glyph(void *arg, char32_t c, gfx_glyph_image_t *image)
{
	const struct toaru_glyph *g;

	g = toaru_glyph_get(toaru_font_sans, title_size, c);
	if (g == NULL)
		return ENOENT;

	image->advance = g->advance;
	image->rect.p0.x = g->x;
	image->rect.p0.y = g->y;
	image->rect.p1.x = g->x + g->width;
	image->rect.p1.y = g->y + g->height;
	image->coverage = g->coverage;
	return EOK;
}

/** Create bigger font for the title, use the standard one if it fails. */
static void create_title_font(diskutil_t *du)
{
	gfx_typeface_t *tface;
	gfx_font_props_t props;
	gfx_font_metrics_t metrics;

	du->title_font = ui_resource_get_font(du->res);
	if (toaru_glyph_get(toaru_font_sans, title_size, 'x') == NULL ||
	    gfx_typeface_create(du->gc, &tface) != EOK)
		return;

	gfx_font_props_init(&props);
	props.size = title_size;
	gfx_font_metrics_init(&metrics);
	metrics.ascent = 14;
	metrics.descent = 4;

	if (gfx_font_create(tface, &props, &metrics, &du->title_font) == EOK)
		gfx_font_set_source(du->title_font, title_glyph, NULL);
	else
		du->title_font = ui_resource_get_font(du->res);
}

static errno_t create_controls(diskutil_t *du)
{
	ui_fixed_t *fixed;
	gfx_rect_t rect;
	errno_t rc;

	rc = ui_fixed_create(&fixed);
	if (rc != EOK)
		return rc;

	rc = ui_control_new(&du_ctl_ops, du, &du->ctl);
	if (rc != EOK)
		return rc;

	/* Buttons are painted by the control, because some can be gray */
	rc = ui_fixed_add(fixed, du->ctl);
	if (rc != EOK)
		return rc;

	for (int i = 0; i < btn_count; i++) {
		rc = ui_pbutton_create(du->res, "", &du->btn[i]);
		if (rc != EOK)
			return rc;

		rect.p0.x = du->rect.p0.x + pane_x + i * (btn_w + 9);
		rect.p0.y = du->rect.p0.y + btn_y;
		rect.p1.x = rect.p0.x + btn_w;
		rect.p1.y = rect.p0.y + btn_h;
		ui_pbutton_set_rect(du->btn[i], &rect);
		ui_pbutton_set_cb(du->btn[i], &button_cb, du);

		rc = ui_fixed_add(fixed, ui_pbutton_ctl(du->btn[i]));
		if (rc != EOK)
			return rc;
	}

	ui_window_add(du->window, ui_fixed_ctl(fixed));
	return EOK;
}

int main(int argc, char *argv[])
{
	const char *display_spec = UI_ANY_DEFAULT;
	static diskutil_t du;
	ui_wnd_params_t params;
	gfx_rect_t rect;
	gfx_rect_t wrect;
	gfx_coord2_t off;
	fid_t fid;
	errno_t rc;

	if (argc == 3 && str_cmp(argv[1], "-d") == 0) {
		display_spec = argv[2];
	} else if (argc != 1) {
		printf("Syntax: %s [-d <display>]\n", NAME);
		return 1;
	}

	rc = fdisk_create(&du.fdisk);
	if (rc != EOK) {
		printf("Error initializing disk management: %s.\n",
		    str_error(rc));
		return 1;
	}

	rc = ui_create(display_spec, &du.ui);
	if (rc != EOK) {
		printf("Error creating UI on display %s.\n", display_spec);
		return 1;
	}

	if (ui_is_textmode(du.ui)) {
		printf("%s needs graphics, use 'fdisk' instead.\n", NAME);
		ui_destroy(du.ui);
		return 1;
	}

	rect.p0.x = 0;
	rect.p0.y = 0;
	rect.p1.x = app_width;
	rect.p1.y = app_height;

	ui_wnd_params_init(&params);
	params.caption = "Disk Utility";
	ui_wdecor_rect_from_app(du.ui, params.style, &rect, &wrect);
	off = wrect.p0;
	gfx_rect_rtranslate(&off, &wrect, &params.rect);

	rc = ui_window_create(du.ui, &params, &du.window);
	if (rc != EOK) {
		printf("Error creating window.\n");
		return 1;
	}

	du.res = ui_window_get_res(du.window);
	du.gc = ui_window_get_gc(du.window);
	ui_window_get_app_rect(du.window, &du.rect);
	ui_window_set_cb(du.window, &window_cb, &du);
	create_title_font(&du);

	for (int i = 0; i < clr_count; i++) {
		rc = gfx_color_new_rgb_i16(0, 0, 0, &du.color[i]);
		if (rc != EOK) {
			printf("Out of memory.\n");
			return 1;
		}
	}
	wnd_theme(du.window, &du);

	rc = create_controls(&du);
	if (rc != EOK) {
		printf("Error creating controls.\n");
		return 1;
	}

	/* Disks are going to be read by refresh_fibril */
	du.busy = true;

	rc = ui_window_paint(du.window);
	if (rc != EOK) {
		printf("Error painting window.\n");
		return 1;
	}

	/* Buttons were painted again by the window */
	(void) du_paint(&du);

	fid = fibril_create(refresh_fibril, &du);
	if (fid == 0) {
		printf("Out of memory.\n");
		return 1;
	}
	fibril_add_ready(fid);

	ui_run(du.ui);

	/* Controls and colors are released together with the task */
	return 0;
}

/** @}
 */
