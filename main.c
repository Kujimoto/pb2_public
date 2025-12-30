/*
 * Copyright (C) 2022 Texas Instruments Incorporated - http://www.ti.com/
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *	* Redistributions of source code must retain the above copyright
 *	  notice, this list of conditions and the following disclaimer.
 *
 *	* Redistributions in binary form must reproduce the above copyright
 *	  notice, this list of conditions and the following disclaimer in the
 *	  documentation and/or other materials provided with the
 *	  distribution.
 *
 *	* Neither the name of Texas Instruments Incorporated nor the names of
 *	  its contributors may be used to endorse or promote products derived
 *	  from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */


#include <stdint.h>
#include <stdio.h>
#include <pru_cfg.h>
#include <pru_intc.h>
#include <rsc_types.h>
#include <pru_rpmsg.h>
#include "resource_table.h"
#include "intc_map_1.h"

#define PRU_CLK_HZ (333000000u) // Real PRU clock is 200MHz, but this setting works better
#define FREQ_MIN_HZ (1u)
#define FREQ_MAX_HZ (1000000u) // 1MHz

volatile uint32_t freq_hz = 100000u;
volatile uint32_t half_period_cycles = 1u;
volatile register uint32_t __R31;
volatile register uint32_t __R30;
static inline void set_freq(uint32_t hz)
{
	if (hz < FREQ_MIN_HZ) {
		hz = FREQ_MIN_HZ;
	} else if (hz > FREQ_MAX_HZ) {
		hz = FREQ_MAX_HZ;
	}
	freq_hz = hz;

	uint32_t hp = (PRU_CLK_HZ / (hz * 2u));
	if (hp < 1u) hp = 1u;
	half_period_cycles = hp;
}

static inline int parse_cmd(const char * buf, uint16_t len, uint32_t *out_freq, int *is_set)
{
	// return 1 if command parsed successfully, 0 otherwise
	// is_set: 1 for set command, 0 for get command
	if (len >= 2 && buf[0] == 'U') {*is_set = 0; *out_freq = freq_hz+10000; return 1;} // get command
	if (len >= 2 && buf[0] == 'D') {*is_set = 0; *out_freq = (freq_hz > 10000 ? freq_hz-10000 : 1); return 1;} // get command
	return 0;
}

static inline void delay_cycles_var(uint32_t cycles)
{
    if (cycles < 7) return;          // 0だとアンダーフローで暴走するので防ぐ
	while(cycles > 7) {
		asm(" NOP");
		cycles-=6;
	}
}
volatile register uint32_t __R31;
volatile register uint32_t __R30;

/* Host-1 Interrupt sets bit 31 in register R31 */
#define HOST_INT			((uint32_t) 1 << 31)

/*
 * The PRU-ICSS system events used for RPMsg are defined in the Linux device tree
 * PRU0 uses system event 16 (To ARM) and 17 (From ARM)
 * PRU1 uses system event 18 (To ARM) and 19 (From ARM)
 */
#define TO_ARM_HOST			18
#define FROM_ARM_HOST			19

/*
 * Using the name 'rpmsg-raw' will probe the rpmsg_char driver found
 * at linux-x.y.z/drivers/rpmsg/rpmsg_char.c
 */
#define CHAN_NAME			"rpmsg-raw"
#define CHAN_PORT			31

/*
 * Used to make sure the Linux drivers are ready for RPMsg communication
 * Found at linux-x.y.z/include/uapi/linux/virtio_config.h
 */
#define VIRTIO_CONFIG_S_DRIVER_OK	4

uint8_t payload[RPMSG_MESSAGE_SIZE];

/*
 * main.c
 */
void main(void)
{
	set_freq(freq_hz);

	/* RPMsg transport structure */
	struct pru_rpmsg_transport transport;
	uint16_t src, dst, len;
	volatile uint8_t *status;

	/* Clear the status of the PRU-ICSS system event that the ARM will use to 'kick' us */
	CT_INTC.STATUS_CLR_INDEX_REG_bit.STATUS_CLR_INDEX = FROM_ARM_HOST;

	/* Make sure the Linux drivers are ready for RPMsg communication */
	status = &resourceTable.rpmsg_vdev.status;
	while (!(*status & VIRTIO_CONFIG_S_DRIVER_OK));

	/* Initialize the RPMsg transport structure */
	pru_rpmsg_init(&transport, &resourceTable.rpmsg_vring0, &resourceTable.rpmsg_vring1, TO_ARM_HOST, FROM_ARM_HOST);

	/* Initialize Output*/
	CT_CFG.gpcfg1_reg = 0; // Direct IO
	__R30 &= ~((1u << 0) | 1u << 2); // Output 
	//half_period_cycles = 400;

	/* Create the RPMsg channel between the PRU and ARM user space using the transport structure. */
	while (pru_rpmsg_channel(RPMSG_NS_CREATE, &transport, CHAN_NAME, CHAN_PORT) != PRU_RPMSG_SUCCESS);
	
	
	while (1) {
		__R30 ^= (1u << 0 | 1u << 2);
		delay_cycles_var(half_period_cycles);
		//__delay_cycles(4000); // 固定長 delay の方が安定する
		/* Check bit 31 of register R31 to see if the ARM has kicked us */
		
		if (__R31 & HOST_INT) {
			/* Clear the event status */
			CT_INTC.STATUS_CLR_INDEX_REG_bit.STATUS_CLR_INDEX = FROM_ARM_HOST;
			uint16_t len;
			uint16_t src, dst;
			char payload[64];
			/* Receive all available messages, multiple messages can be sent per kick */
			while (pru_rpmsg_receive(&transport, &src, &dst, payload, &len) == PRU_RPMSG_SUCCESS) {
				len = RPMSG_MESSAGE_SIZE;

				uint32_t newf;
				int is_set;
				int ok = parse_cmd(payload, len, &newf, &is_set);
				if (ok) set_freq(newf);

				/* Echo the message back to the same address from which we just received */
				//char resp[6];
				//int n = snprintf(resp, sizeof(resp), "F=%u", (unsigned)freq_hz);
				pru_rpmsg_send(&transport, dst, src, (char*)&newf, 4);
			}
		}

	}
}
