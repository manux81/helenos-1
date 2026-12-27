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

/** @addtogroup printsrv
 * @{
 */
/**
 * @file Looking for printers in the local network
 *
 * Multicast DNS (RFC 6762) with DNS service discovery (RFC 6763). Questions
 * are sent from an ordinary port, therefore answers come directly to us and it
 * is not necessary to receive multicast.
 */

#include <errno.h>
#include <fibril_synch.h>
#include <inet/addr.h>
#include <inet/endpoint.h>
#include <inet/udp.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "mdns.h"

enum {
	mdns_port = 5353,
	name_size = 256,
	records_max = 512,
	packet_max = 9000,
	/** A question is repeated, packets may be lost */
	attempts = 3,
	attempt_usec = 1000000,

	type_a = 1,
	type_ptr = 12,
	type_txt = 16,
	type_srv = 33
};

/** Received record */
typedef struct {
	char name[name_size];
	uint16_t type;
	/** Name for PTR and SRV */
	char target[name_size];
	uint16_t port;
	uint32_t address;
	/** Copy of data for TXT */
	uint8_t *data;
	size_t size;
} record_t;

/** Communication with other computers in the network */
typedef struct {
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	udp_t *udp;
	udp_assoc_t *assoc;
	record_t *records;
	size_t count;
	uint8_t packet[packet_max];
} query_t;

/*
 * Reading of packets
 */

static unsigned get16(const uint8_t *p)
{
	return (p[0] << 8) | p[1];
}

/** Read name which can continue at another place in the packet.
 *
 * @param pos Position, it is moved behind the name
 * @param name Buffer of size name_size. A dot inside of a part is escaped.
 */
static bool get_name(const uint8_t *data, size_t size, size_t *pos,
    char *name)
{
	size_t p = *pos;
	size_t n = 0;
	bool jumped = false;

	for (int steps = 0; steps < 128 && p < size; steps++) {
		size_t len = data[p++];

		if (len == 0) {
			if (!jumped)
				*pos = p;
			name[n] = '\0';
			return true;
		}
		if ((len & 0xc0) == 0xc0) {
			if (p >= size)
				return false;
			if (!jumped)
				*pos = p + 1;
			jumped = true;
			p = ((len & 0x3f) << 8) | data[p];
			continue;
		}
		if ((len & 0xc0) != 0 || size - p < len)
			return false;
		if (n > 0)
			name[n++] = '.';
		for (size_t i = 0; i < len; i++) {
			uint8_t c = data[p++];

			if (n + 4 >= name_size)
				return false;
			if (c == '.' || c == '\\')
				name[n++] = '\\';
			name[n++] = c < ' ' || c == 0x7f ? ' ' : c;
		}
		if (n + 4 >= name_size)
			return false;
	}
	return false;
}

static bool same_record(const record_t *a, const record_t *b)
{
	return a->type == b->type && str_casecmp(a->name, b->name) == 0 &&
	    (a->type != type_ptr || str_casecmp(a->target, b->target) == 0);
}

static void add_record(query_t *q, record_t *rec)
{
	for (size_t i = 0; i < q->count; i++) {
		if (same_record(&q->records[i], rec)) {
			free(rec->data);
			return;
		}
	}
	if (q->count < records_max)
		q->records[q->count++] = *rec;
	else
		free(rec->data);
}

/** Read an answer. It can come from anybody. */
static void parse_packet(query_t *q, const uint8_t *data, size_t size)
{
	size_t pos = 12;
	unsigned questions, count;
	char name[name_size];

	if (size < 12 || (data[2] & 0x80) == 0)
		return;
	questions = get16(data + 4);
	count = get16(data + 6) + get16(data + 8) + get16(data + 10);

	for (unsigned i = 0; i < questions; i++) {
		if (!get_name(data, size, &pos, name) || size - pos < 4)
			return;
		pos += 4;
	}

	for (unsigned i = 0; i < count; i++) {
		record_t rec;
		size_t end;

		memset(&rec, 0, sizeof(rec));
		if (!get_name(data, size, &pos, rec.name) || size - pos < 10)
			return;
		rec.type = get16(data + pos);
		end = pos + 10 + get16(data + pos + 8);
		pos += 10;
		if (end > size)
			return;

		switch (rec.type) {
		case type_a:
			if (end - pos == 4) {
				rec.address = (get16(data + pos) << 16) |
				    get16(data + pos + 2);
				add_record(q, &rec);
			}
			break;
		case type_ptr:
			if (get_name(data, end, &pos, rec.target))
				add_record(q, &rec);
			break;
		case type_srv:
			if (end - pos < 7)
				break;
			rec.port = get16(data + pos + 4);
			pos += 6;
			if (get_name(data, end, &pos, rec.target))
				add_record(q, &rec);
			break;
		case type_txt:
			rec.size = end - pos;
			rec.data = malloc(rec.size + 1);
			if (rec.data != NULL) {
				memcpy(rec.data, data + pos, rec.size);
				add_record(q, &rec);
			}
			break;
		}
		pos = end;
	}
}

static void recv_msg(udp_assoc_t *assoc, udp_rmsg_t *rmsg)
{
	query_t *q = udp_assoc_userptr(assoc);
	size_t size = udp_rmsg_size(rmsg);
	size_t pos = 0;

	fibril_mutex_lock(&q->lock);
	while (pos < size && size <= packet_max) {
		size_t n = size - pos < 1024 ? size - pos : 1024;

		if (udp_rmsg_read(rmsg, pos, q->packet + pos, n) != EOK)
			break;
		pos += n;
	}
	if (pos == size)
		parse_packet(q, q->packet, size);
	fibril_mutex_unlock(&q->lock);
	fibril_condvar_broadcast(&q->cv);
}

static void recv_err(udp_assoc_t *assoc, udp_rerr_t *rerr)
{
	(void) assoc;
	(void) rerr;
}

static void link_state(udp_assoc_t *assoc, udp_link_state_t state)
{
	(void) assoc;
	(void) state;
}

static udp_cb_t query_cb = {
	.recv_msg = recv_msg,
	.recv_err = recv_err,
	.link_state = link_state
};

/*
 * Questions
 */

static void query_fini(query_t *q)
{
	if (q->assoc != NULL)
		udp_assoc_destroy(q->assoc);
	if (q->udp != NULL)
		udp_destroy(q->udp);
	for (size_t i = 0; i < q->count; i++)
		free(q->records[i].data);
	free(q->records);
	free(q);
}

static errno_t query_create(query_t **rq)
{
	query_t *q = calloc(1, sizeof(query_t));
	inet_ep2_t epp;
	errno_t rc;

	if (q == NULL)
		return ENOMEM;
	fibril_mutex_initialize(&q->lock);
	fibril_condvar_initialize(&q->cv);
	q->records = calloc(records_max, sizeof(record_t));
	if (q->records == NULL) {
		free(q);
		return ENOMEM;
	}

	/* Answers come from any address */
	inet_ep2_init(&epp);
	rc = udp_create(&q->udp);
	if (rc == EOK)
		rc = udp_assoc_create(q->udp, &epp, &query_cb, q, &q->assoc);
	if (rc != EOK) {
		query_fini(q);
		return rc;
	}
	*rq = q;
	return EOK;
}

/** Add question to a packet.
 *
 * @return @c false if it does not fit
 */
static bool add_question(uint8_t *packet, size_t *size, size_t max,
    const char *name, uint16_t type)
{
	size_t pos = *size;
	size_t start = pos++;

	if (pos + str_size(name) + 6 > max)
		return false;
	for (; *name != '\0'; name++) {
		if (*name == '.') {
			packet[start] = pos - start - 1;
			start = pos++;
			continue;
		}
		if (*name == '\\' && name[1] != '\0')
			++name;
		packet[pos++] = *name;
	}
	packet[start] = pos - start - 1;
	if (packet[start] > 0)
		packet[pos++] = 0;
	packet[pos++] = 0;
	packet[pos++] = type;
	packet[pos++] = 0;
	packet[pos++] = 1;
	*size = pos;
	packet[5]++;
	return true;
}

static errno_t send_packet(query_t *q, uint8_t *packet, size_t size)
{
	inet_ep_t remote;

	inet_ep_init(&remote);
	inet_addr(&remote.addr, 224, 0, 0, 251);
	remote.port = mdns_port;
	return udp_assoc_send_msg(q->assoc, &remote, packet, size);
}

static const record_t *find_record(const query_t *q, const char *name,
    uint16_t type)
{
	for (size_t i = 0; i < q->count; i++) {
		if (q->records[i].type == type &&
		    str_casecmp(q->records[i].name, name) == 0)
			return &q->records[i];
	}
	return NULL;
}

/** Determine whether a name is not in DNS. */
bool mdns_is_local(const char *host)
{
	size_t size = str_size(host);

	return size > 6 && str_casecmp(host + size - 6, ".local") == 0;
}

/** Find address of a computer in the local network.
 *
 * @param host Name that ends with .local
 * @param address Buffer for the address
 * @param size Size of the buffer
 */
errno_t mdns_resolve(const char *host, char *address, size_t size)
{
	uint8_t packet[512] = { 0 };
	size_t packet_size = 12;
	const record_t *rec = NULL;
	query_t *q;
	errno_t rc;

	if (!add_question(packet, &packet_size, sizeof(packet), host, type_a))
		return EINVAL;
	rc = query_create(&q);
	if (rc != EOK)
		return rc;

	for (int i = 0; i < attempts && rec == NULL && rc == EOK; i++) {
		rc = send_packet(q, packet, packet_size);
		fibril_mutex_lock(&q->lock);
		while (rc == EOK && (rec = find_record(q, host, type_a)) ==
		    NULL) {
			if (fibril_condvar_wait_timeout(&q->cv, &q->lock,
			    attempt_usec) != EOK)
				break;
		}
		fibril_mutex_unlock(&q->lock);
	}
	if (rec != NULL) {
		uint32_t a = rec->address;

		(void) snprintf(address, size, "%u.%u.%u.%u",
		    (unsigned) (a >> 24), (unsigned) (a >> 16) & 255,
		    (unsigned) (a >> 8) & 255, (unsigned) a & 255);
	} else if (rc == EOK) {
		rc = ENOENT;
	}
	query_fini(q);
	return rc;
}

/** Find value in a TXT record. */
static bool get_txt(const record_t *txt, const char *key, char *value,
    size_t size)
{
	size_t len = str_size(key);
	size_t pos = 0;

	value[0] = '\0';
	while (txt != NULL && pos < txt->size) {
		size_t n = txt->data[pos++];
		const char *item = (const char *) txt->data + pos;

		if (n > txt->size - pos)
			return false;
		if (n > len && item[len] == '=' &&
		    str_lcasecmp(item, key, len) == 0) {
			n -= len + 1;
			if (n >= size)
				n = size - 1;
			for (size_t i = 0; i < n; i++) {
				char c = item[len + 1 + i];

				value[i] = (uint8_t) c < ' ' ? ' ' : c;
			}
			value[n] = '\0';
			return n > 0;
		}
		pos += n;
	}
	return false;
}

/** Make name from the first part of a service, for example "Office Printer"
 * from "Office Printer._ipp._tcp.local".
 */
static void instance_name(const char *service, char *name, size_t size)
{
	size_t n = 0;

	while (*service != '\0' && *service != '.' && n + 1 < size) {
		if (*service == '\\' && service[1] != '\0')
			++service;
		name[n++] = *service++;
	}
	name[n] = '\0';
}

/** Describe a found service.
 *
 * @return @c false if something about it is not known yet
 */
static bool describe(const query_t *q, const record_t *ptr,
    print_printer_info_t *info)
{
	const record_t *srv = find_record(q, ptr->target, type_srv);
	const record_t *txt = find_record(q, ptr->target, type_txt);
	bool secure = str_lcasecmp(ptr->name, "_ipps.", 6) == 0;
	char path[128];
	char value[128];

	if (srv == NULL || txt == NULL)
		return false;
	memset(info, 0, sizeof(*info));
	instance_name(ptr->target, info->name, sizeof(info->name));
	if (!get_txt(txt, "rp", path, sizeof(path)))
		str_cpy(path, sizeof(path), "ipp/print");
	(void) snprintf(info->uri, sizeof(info->uri), "%s://%.100s:%u/%s",
	    secure ? "ipps" : "ipp", srv->target, (unsigned) srv->port,
	    path[0] == '/' ? path + 1 : path);
	(void) get_txt(txt, "ty", info->model, sizeof(info->model));
	(void) get_txt(txt, "note", info->location, sizeof(info->location));
	if (get_txt(txt, "pdl", value, sizeof(value))) {
		info->pdf = str_str(value, "application/pdf") != NULL;
		info->raster = str_str(value, "image/pwg-raster") != NULL;
	}
	(void) get_txt(txt, "Color", value, sizeof(value));
	info->color = value[0] == 'T' || value[0] == 't';
	(void) get_txt(txt, "Duplex", value, sizeof(value));
	info->duplex = value[0] == 'T' || value[0] == 't';
	return true;
}

/** Find printers in the network. It takes a few seconds.
 *
 * @param rfound Place to store array of printers, the caller frees it
 * @param rcount Place to store their number
 */
errno_t mdns_discover(print_printer_info_t **rfound, size_t *rcount)
{
	static const char *const services[] = {
		"_ipp._tcp.local", "_ipps._tcp.local"
	};
	print_printer_info_t *found;
	size_t count = 0;
	query_t *q;
	errno_t rc;

	found = calloc(print_printers_max, sizeof(print_printer_info_t));
	if (found == NULL)
		return ENOMEM;
	rc = query_create(&q);
	if (rc != EOK) {
		free(found);
		return rc;
	}

	for (int i = 0; i < attempts && rc == EOK; i++) {
		uint8_t packet[1200] = { 0 };
		size_t size = 12;

		for (int s = 0; s < 2; s++)
			(void) add_question(packet, &size, sizeof(packet),
			    services[s], type_ptr);

		/* Ask for what the printers have not said by themselves */
		fibril_mutex_lock(&q->lock);
		for (size_t j = 0; j < q->count; j++) {
			const record_t *rec = &q->records[j];

			if (rec->type != type_ptr)
				continue;
			if (find_record(q, rec->target, type_srv) == NULL)
				(void) add_question(packet, &size,
				    sizeof(packet), rec->target, type_srv);
			if (find_record(q, rec->target, type_txt) == NULL)
				(void) add_question(packet, &size,
				    sizeof(packet), rec->target, type_txt);
		}
		fibril_mutex_unlock(&q->lock);

		rc = send_packet(q, packet, size);
		fibril_usleep(attempt_usec);
	}

	fibril_mutex_lock(&q->lock);
	/* The same printer with encryption is offered only if it is the only
	 * way, its certificate is usually not known to anybody.
	 */
	for (int s = 0; s < 2; s++) {
		for (size_t i = 0; i < q->count && count < print_printers_max;
		    i++) {
			const record_t *rec = &q->records[i];
			bool known = false;

			if (rec->type != type_ptr || str_casecmp(rec->name,
			    services[s]) != 0 ||
			    !describe(q, rec, &found[count]))
				continue;
			for (size_t j = 0; j < count; j++)
				known |= str_cmp(found[j].name,
				    found[count].name) == 0;
			if (!known)
				++count;
		}
	}
	fibril_mutex_unlock(&q->lock);
	query_fini(q);

	*rfound = found;
	*rcount = count;
	return rc;
}

/** @}
 */
