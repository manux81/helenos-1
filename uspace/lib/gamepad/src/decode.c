/*
 * Copyright (c) 2027 Manuele Conti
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

/** @addtogroup libgamepad
 * @{
 */
/**
 * @file Reading of reports from gamepads
 *
 * There are three kinds: devices which describe their reports by USB HID,
 * controllers for Xbox 360, and those for PlayStation 3, whose description is
 * not useful. Cheap controllers can pretend to be any of them.
 */

#include <errno.h>
#include <gamepad_srv.h>
#include <mem.h>

/** Pages of usages in USB HID, they are in the upper half */
#define DESKTOP(u) (0x010000u | (u))
#define SIMULATION(u) (0x020000u | (u))
#define BUTTON_PAGE 9

enum {
	usage_joystick = 0x04,
	usage_gamepad = 0x05,
	usage_controller = 0x08,
	usage_x = 0x30,
	usage_y = 0x31,
	usage_z = 0x32,
	usage_rx = 0x33,
	usage_ry = 0x34,
	usage_rz = 0x35,
	usage_hat = 0x39,
	usage_up = 0x90,
	usage_down = 0x91,
	usage_right = 0x92,
	usage_left = 0x93,
	usage_accelerator = 0xc4,
	usage_brake = 0xc5
};

enum {
	vendor_microsoft = 0x045e,
	vendor_sony = 0x054c,
	product_ps3 = 0x0268
};

/** Nothing is at this place */
#define NONE gamepad_buttons

/* Orders of buttons. HID has only numbers for them, so makers put them as they
 * like, but almost all use one of these. */
enum {
	/** Old controllers for computers made like PlayStation */
	order_usual,
	/** Android, it has places for C and Z */
	order_android,
	order_microsoft,
	order_sony
};

static const uint8_t orders[][16] = {
	[order_usual] = {
		gamepad_y, gamepad_b, gamepad_a, gamepad_x,
		gamepad_lb, gamepad_rb, gamepad_lt, gamepad_rt,
		gamepad_back, gamepad_start, gamepad_left_stick,
		gamepad_right_stick, gamepad_guide, NONE, NONE, NONE
	},
	[order_android] = {
		gamepad_a, gamepad_b, NONE, gamepad_x,
		gamepad_y, NONE, gamepad_lb, gamepad_rb,
		gamepad_lt, gamepad_rt, gamepad_back, gamepad_start,
		gamepad_guide, gamepad_left_stick, gamepad_right_stick, NONE
	},
	[order_microsoft] = {
		gamepad_a, gamepad_b, gamepad_x, gamepad_y,
		gamepad_lb, gamepad_rb, gamepad_back, gamepad_start,
		gamepad_left_stick, gamepad_right_stick, gamepad_guide, NONE,
		NONE, NONE, NONE, NONE
	},
	[order_sony] = {
		gamepad_x, gamepad_a, gamepad_b, gamepad_y,
		gamepad_lb, gamepad_rb, gamepad_lt, gamepad_rt,
		gamepad_back, gamepad_start, gamepad_left_stick,
		gamepad_right_stick, gamepad_guide, NONE, NONE, NONE
	}
};

/** Order of buttons of PlayStation 3 from the second byte of its reports */
static const uint8_t ps3_order[] = {
	gamepad_back, gamepad_left_stick, gamepad_right_stick, gamepad_start,
	gamepad_up, gamepad_right, gamepad_down, gamepad_left,
	gamepad_lt, gamepad_rt, gamepad_lb, gamepad_rb,
	gamepad_y, gamepad_b, gamepad_a, gamepad_x, gamepad_guide
};

/** The same for Xbox 360 */
static const uint8_t xbox_order[] = {
	gamepad_up, gamepad_down, gamepad_left, gamepad_right,
	gamepad_start, gamepad_back, gamepad_left_stick, gamepad_right_stick,
	gamepad_lb, gamepad_rb, gamepad_guide, NONE,
	gamepad_a, gamepad_b, gamepad_x, gamepad_y
};

/** Values which are valid until they are changed by the description */
typedef struct {
	uint16_t page;
	int32_t min;
	int32_t max;
	uint32_t size;
	uint32_t count;
	uint8_t report;
} globals_t;

static const gamepad_field_t *find(const gamepad_map_t *map, uint32_t usage)
{
	for (size_t i = 0; i < map->count; i++) {
		if (map->fields[i].page == usage >> 16 &&
		    map->fields[i].usage == (usage & 0xffff))
			return &map->fields[i];
	}
	return NULL;
}

/** Choose what axes and buttons are for. */
static void choose(gamepad_map_t *map, uint16_t vendor)
{
	bool rx = find(map, DESKTOP(usage_rx)) != NULL &&
	    find(map, DESKTOP(usage_ry)) != NULL;
	bool z = find(map, DESKTOP(usage_z)) != NULL &&
	    find(map, DESKTOP(usage_rz)) != NULL;

	if (rx && (!z || vendor == vendor_microsoft)) {
		map->right_x = DESKTOP(usage_rx);
		map->right_y = DESKTOP(usage_ry);
		if (z) {
			map->left_trigger = DESKTOP(usage_z);
			map->right_trigger = DESKTOP(usage_rz);
		}
	} else if (z) {
		map->right_x = DESKTOP(usage_z);
		map->right_y = DESKTOP(usage_rz);
		if (rx) {
			map->left_trigger = DESKTOP(usage_rx);
			map->right_trigger = DESKTOP(usage_ry);
		}
	}
	if (find(map, SIMULATION(usage_brake)) != NULL &&
	    find(map, SIMULATION(usage_accelerator)) != NULL) {
		map->left_trigger = SIMULATION(usage_brake);
		map->right_trigger = SIMULATION(usage_accelerator);
	}
	map->order = vendor == vendor_microsoft ? order_microsoft :
	    vendor == vendor_sony ? order_sony :
	    map->buttons >= 15 ? order_android : order_usual;
}

/** Read a description of reports.
 *
 * @param map     Place to store what was found
 * @param desc    The description
 * @param size    Its size in bytes
 * @param vendor  Number of the vendor
 * @param product Number of the product
 * @return EOK on success, ENOTSUP if it is not a gamepad
 */
errno_t gamepad_map_hid(gamepad_map_t *map, const uint8_t *desc, size_t size,
    uint16_t vendor, uint16_t product)
{
	globals_t g = { 0 };
	globals_t stack[4];
	size_t depth = 0;
	uint32_t usages[32];
	size_t usage_count = 0;
	uint32_t usage_min = 0;
	uint32_t usage_max = 0;
	bool range = false;
	unsigned collections = 0;
	bool ours = false;
	/* Length of each report until now */
	uint16_t places[256] = { 0 };
	size_t i = 0;

	memset(map, 0, sizeof(*map));
	map->kind = gamepad_hid;
	while (i < size) {
		uint8_t item = desc[i++];
		size_t length = item & 3;
		uint32_t value = 0;
		int32_t number;

		if (item == 0xfe) {
			/* Long items are only for future versions */
			i += i < size ? desc[i] + 2 : 0;
			continue;
		}
		length = length == 3 ? 4 : length;
		if (length > size - i)
			break;
		for (size_t j = 0; j < length; j++)
			value |= (uint32_t) desc[i + j] << (8 * j);
		i += length;
		number = length == 1 ? (int8_t) value : length == 2 ?
		    (int16_t) value : (int32_t) value;

		switch (item & 0xfc) {
		case 0x04:
			g.page = value;
			break;
		case 0x14:
			g.min = number;
			break;
		case 0x24:
			/* It is often written as a number without a sign */
			g.max = number < g.min ? (int32_t) value : number;
			break;
		case 0x74:
			g.size = value;
			break;
		case 0x84:
			g.report = value;
			map->numbered = true;
			break;
		case 0x94:
			g.count = value;
			break;
		case 0xa4:
			if (depth < 4)
				stack[depth++] = g;
			break;
		case 0xb4:
			if (depth > 0)
				g = stack[--depth];
			break;
		case 0x08:
			if (usage_count < 32)
				usages[usage_count++] = length == 4 ? value :
				    (uint32_t) g.page << 16 | value;
			break;
		case 0x18:
			usage_min = value & 0xffff;
			range = true;
			break;
		case 0x28:
			usage_max = value & 0xffff;
			range = true;
			break;
		case 0xa0:
			if (collections++ == 0) {
				uint32_t usage = usage_count > 0 ?
				    usages[usage_count - 1] : 0;

				ours = usage == DESKTOP(usage_joystick) ||
				    usage == DESKTOP(usage_gamepad) ||
				    usage == DESKTOP(usage_controller);
			}
			break;
		case 0xc0:
			if (collections > 0)
				collections--;
			break;
		case 0x80:
			if (g.count > 4096 || g.size > 32)
				return ENOTSUP;
			for (uint32_t j = 0; j < g.count; j++) {
				uint16_t place = places[g.report] + j * g.size;
				gamepad_field_t *f;
				uint32_t usage;

				/* Space, or a list of pressed buttons */
				if (!ours || (value & 3) != 2 || g.size == 0 ||
				    map->count >= GAMEPAD_FIELDS)
					break;
				if (range)
					usage = (uint32_t) g.page << 16 |
					    (usage_min + j);
				else if (usage_count > 0)
					usage = usages[j < usage_count ? j :
					    usage_count - 1];
				else
					break;
				if ((range && usage_min + j > usage_max) ||
				    (!range && j >= usage_count))
					break;
				if (usage >> 16 == BUTTON_PAGE) {
					unsigned n = usage & 0xffff;

					if (n == 0 || n > 32)
						continue;
					if (n > map->buttons)
						map->buttons = n;
				} else if (usage >> 16 > 2) {
					continue;
				}
				f = &map->fields[map->count++];
				f->report = g.report;
				f->size = g.size;
				f->place = place;
				f->page = usage >> 16;
				f->usage = usage & 0xffff;
				f->min = g.min;
				f->max = g.max;
			}
			places[g.report] += g.count * g.size;
			break;
		default:
			break;
		}
		/* These are valid only for one main item */
		if ((item & 0x0c) == 0) {
			usage_count = 0;
			range = false;
		}
	}
	if (vendor == vendor_sony && product == product_ps3) {
		map->kind = gamepad_ps3;
		map->buttons = sizeof(ps3_order);
		return EOK;
	}
	if (find(map, DESKTOP(usage_x)) == NULL && map->buttons == 0)
		return ENOTSUP;
	choose(map, vendor);
	return EOK;
}

/** Prepare reading of reports of a controller for Xbox 360. */
void gamepad_map_xbox(gamepad_map_t *map)
{
	memset(map, 0, sizeof(*map));
	map->kind = gamepad_xbox;
	map->buttons = 11;
}

/** Read a number from a report.
 *
 * @param f    Where it is
 * @param data The report without its number
 * @param size Its size in bytes
 * @param rv   Place to store the number
 * @return False if the report is shorter
 */
static bool field_value(const gamepad_field_t *f, const uint8_t *data,
    size_t size, int32_t *rv)
{
	uint32_t v = 0;

	if (f->place + f->size > size * 8)
		return false;
	for (unsigned i = 0; i < f->size; i++) {
		unsigned bit = f->place + i;

		v |= (uint32_t) (data[bit / 8] >> (bit % 8) & 1) << i;
	}
	if (f->min < 0 && f->size < 32 && (v >> (f->size - 1)) != 0)
		v |= ~0u << f->size;
	*rv = v;
	return true;
}

/** Convert a value to another scale.
 *
 * @param f    Its range
 * @param v    The value
 * @param low  Result for the lowest value
 * @param high Result for the highest value
 */
static int16_t scale(const gamepad_field_t *f, int32_t v, int low, int high)
{
	int64_t range = (int64_t) f->max - f->min;
	int64_t part = (int64_t) v - f->min;

	if (range <= 0)
		return 0;
	part = part < 0 ? 0 : part > range ? range : part;
	return low + (part * (high - low) + range / 2) / range;
}

static void press(gamepad_state_t *state, unsigned button, bool down)
{
	if (button < gamepad_buttons && down)
		state->buttons |= 1u << button;
}

/** Use buttons whose order is in a table. */
static void press_all(gamepad_state_t *state, const uint8_t *order,
    size_t count)
{
	for (size_t i = 0; i < count; i++)
		press(state, order[i], state->raw >> i & 1);
}

static int16_t stick_byte(uint8_t v)
{
	return ((int) v * 2 - 255) * 32767 / 255;
}

static int16_t stick_word(const uint8_t *p, bool turn)
{
	int v = (int16_t) (p[0] | p[1] << 8);

	v = turn ? -v : v;
	return v > 32767 ? 32767 : v < -32767 ? -32767 : v;
}

static bool decode_xbox(const uint8_t *data, size_t size,
    gamepad_state_t *state)
{
	/* Other messages are about lights and accessories */
	if (size < 14 || data[0] != 0 || data[1] < 14)
		return false;
	state->buttons = 0;
	state->raw = data[2] | (uint32_t) data[3] << 8;
	press_all(state, xbox_order, sizeof(xbox_order));
	state->left_trigger = data[4] * 32767 / 255;
	state->right_trigger = data[5] * 32767 / 255;
	state->left_x = stick_word(data + 6, false);
	state->left_y = stick_word(data + 8, true);
	state->right_x = stick_word(data + 10, false);
	state->right_y = stick_word(data + 12, true);
	return true;
}

static bool decode_ps3(const uint8_t *data, size_t size,
    gamepad_state_t *state)
{
	if (size < 20 || data[0] != 1)
		return false;
	state->buttons = 0;
	state->raw = data[2] | (uint32_t) data[3] << 8 |
	    (uint32_t) (data[4] & 1) << 16;
	press_all(state, ps3_order, sizeof(ps3_order));
	state->left_x = stick_byte(data[6]);
	state->left_y = stick_byte(data[7]);
	state->right_x = stick_byte(data[8]);
	state->right_y = stick_byte(data[9]);
	state->left_trigger = data[18] * 32767 / 255;
	state->right_trigger = data[19] * 32767 / 255;
	return true;
}

/** Use a direction, zero is up and the others follow clockwise. */
static void press_hat(gamepad_state_t *state, unsigned direction)
{
	press(state, gamepad_up, direction == 7 || direction <= 1);
	press(state, gamepad_right, direction >= 1 && direction <= 3);
	press(state, gamepad_down, direction >= 3 && direction <= 5);
	press(state, gamepad_left, direction >= 5 && direction <= 7);
}

static bool decode_hid(const gamepad_map_t *map, const uint8_t *data,
    size_t size, gamepad_state_t *state)
{
	gamepad_state_t next = *state;
	uint8_t report = 0;
	bool used = false;

	if (map->numbered) {
		if (size == 0)
			return false;
		report = *data++;
		size--;
	}
	next.buttons = 0;
	next.raw = 0;
	if (map->left_trigger == 0) {
		next.left_trigger = 0;
		next.right_trigger = 0;
	}
	for (size_t i = 0; i < map->count; i++) {
		const gamepad_field_t *f = &map->fields[i];
		const uint32_t usage = (uint32_t) f->page << 16 | f->usage;
		int32_t v;

		if (f->report != report || !field_value(f, data, size, &v))
			continue;
		used = true;
		if (f->page == BUTTON_PAGE) {
			if (v != 0)
				next.raw |= 1u << (f->usage - 1);
		} else if (usage == DESKTOP(usage_x)) {
			next.left_x = scale(f, v, -32767, 32767);
		} else if (usage == DESKTOP(usage_y)) {
			next.left_y = scale(f, v, -32767, 32767);
		} else if (usage == map->right_x) {
			next.right_x = scale(f, v, -32767, 32767);
		} else if (usage == map->right_y) {
			next.right_y = scale(f, v, -32767, 32767);
		} else if (usage == map->left_trigger) {
			next.left_trigger = scale(f, v, 0, 32767);
		} else if (usage == map->right_trigger) {
			next.right_trigger = scale(f, v, 0, 32767);
		} else if (usage == DESKTOP(usage_hat)) {
			/* Other values mean that it is in the middle */
			if (v >= f->min && v <= f->max && f->max > f->min)
				press_hat(&next, (v - f->min) * 8 /
				    (f->max - f->min + 1));
		} else if (usage == DESKTOP(usage_up)) {
			press(&next, gamepad_up, v != 0);
		} else if (usage == DESKTOP(usage_down)) {
			press(&next, gamepad_down, v != 0);
		} else if (usage == DESKTOP(usage_left)) {
			press(&next, gamepad_left, v != 0);
		} else if (usage == DESKTOP(usage_right)) {
			press(&next, gamepad_right, v != 0);
		}
	}
	if (!used)
		return false;
	press_all(&next, orders[map->order], sizeof(orders[0]));
	*state = next;
	return true;
}

/** Read a report.
 *
 * @param map   How to read it
 * @param data  The report as it came from the device
 * @param size  Its size in bytes
 * @param state State which is changed by it
 * @return False if it is not about buttons and sticks
 */
bool gamepad_decode(const gamepad_map_t *map, const uint8_t *data, size_t size,
    gamepad_state_t *state)
{
	bool used = map->kind == gamepad_xbox ? decode_xbox(data, size, state) :
	    map->kind == gamepad_ps3 ? decode_ps3(data, size, state) :
	    decode_hid(map, data, size, state);

	if (!used)
		return false;
	/* Triggers can be only buttons, or only move, or both */
	press(state, gamepad_lt, state->left_trigger > 8000);
	press(state, gamepad_rt, state->right_trigger > 8000);
	if (state->left_trigger == 0 && state->buttons >> gamepad_lt & 1)
		state->left_trigger = 32767;
	if (state->right_trigger == 0 && state->buttons >> gamepad_rt & 1)
		state->right_trigger = 32767;
	state->reports++;
	return true;
}

/** @}
 */
