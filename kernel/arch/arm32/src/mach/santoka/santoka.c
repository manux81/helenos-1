/*
 * Copyright (c) 2021 Manuele Conti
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

/** @addtogroup kernel_arm32_santoka
 * @{
 */
/** @file
 *  @brief Santoka platform driver.
 */

#include <arch/exception.h>
#include <arch/mach/santoka/santoka.h>
#include <assert.h>
#include <arch/mm/page.h>
#include <mm/page.h>
#include <mm/km.h>
#include <genarch/fb/fb.h>
#include <abi/fb/visuals.h>
#include <genarch/srln/srln.h>
#include <stdbool.h>
#include <sysinfo/sysinfo.h>
#include <interrupt.h>
#include <ddi/ddi.h>

#define SNK_DEFAULT_MEMORY_START	0
#define SNK_DEFAULT_MEMORY_SIZE		0x08000000
#define SNK_MEMORY_SKIP			0x8000

static void santoka_init(void);
static void santoka_timer_irq_start(void);
static void santoka_cpu_halt(void);
static void santoka_get_memory_extents(uintptr_t *start, size_t *size);
static void santoka_irq_exception(unsigned int exc_no, istate_t *istate);
static void santoka_frame_init(void);
static void santoka_output_init(void);
static void santoka_input_init(void);
static size_t santoka_get_irq_count(void);
static const char *santoka_get_platform_name(void);

static struct {
} sntk;

struct arm_machine_ops santoka_machine_ops = {
	santoka_init,
	santoka_timer_irq_start,
	santoka_cpu_halt,
	santoka_get_memory_extents,
	santoka_irq_exception,
	santoka_frame_init,
	santoka_output_init,
	santoka_input_init,
	santoka_get_irq_count,
	santoka_get_platform_name
};

static irq_ownership_t santoka_timer_irq_claim(irq_t *irq)
{
	return IRQ_ACCEPT;
}

static void santoka_timer_irq_handler(irq_t *irq)
{
}

static void santoka_init(void)
{
}

static void santoka_timer_irq_start(void)
{
}

static void santoka_cpu_halt(void)
{
	while (true)
		;
}

/** Get extents of available memory.
 *
 * @param start		Place to store memory start address (physical).
 * @param size		Place to store memory size.
 */
static void santoka_get_memory_extents(uintptr_t *start, size_t *size)
{
}

static void santoka_irq_exception(unsigned int exc_no, istate_t *istate)
{
}

static void santoka_frame_init(void)
{
}

static void santoka_output_init(void)
{
}

static void santoka_input_init(void)
{
	srln_instance_t *srln_instance = srln_init();
	if (srln_instance) {
		indev_t *sink = stdin_wire();
		indev_t *srln = srln_wire(srln_instance, sink);

	}
}

size_t santoka_get_irq_count(void)
{
	return 0;
}

const char *santoka_get_platform_name(void)
{
	return "santoka";
}

/** @}
 */
