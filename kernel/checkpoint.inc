// SPDX-License-Identifier: BSD-2-Clause-Patent
// Single CPU internal diagnostic. Stop at setconf before any root search.
volatile unsigned int surface_m2_checkpoint;
extern volatile unsigned int surface_m2_stage, surface_m2_crypto_stage;
extern volatile uint32_t armcpu_gic_ready, armcpu_irq_phase;
extern volatile uint64_t armcpu_timer_interrupts;
extern unsigned int real_ncpus;
extern void console_suspend(void);

static void
surface_m2_show_result(void)
{
	const uint64_t hcr = __builtin_arm_rsr64("HCR_EL2");
	const uint64_t host = (1ULL << 34) | (1ULL << 27);
	const uint64_t frequency = __builtin_arm_rsr64("CNTFRQ_EL0");
	const uint64_t ticks = armcpu_timer_interrupts;
	const unsigned int pages = (unsigned int)PAGE_SIZE;
	const int passed = __builtin_arm_rsr64("CurrentEL") == 8 &&
	    __builtin_arm_rsr64("SPSel") == 0 && (hcr & (host | 1)) == host &&
	    (__builtin_arm_rsr64("SCTLR_EL2") & 1) != 0 &&
	    real_ncpus == 1 && pages == 4096 && surface_m2_stage == 3 &&
	    surface_m2_crypto_stage == 4 && frequency == 19200000 &&
	    armcpu_gic_ready == 1 && armcpu_irq_phase == 0 && ticks > 0;

	console_suspend(); // Drain the ring, then print synchronously to the console.
	printf("\n============================================================\n");
	printf("  SURFACE M2   k27   single CPU checkpoint\n");
	printf("  CurrentEL=%u  E2H=%u  TGE=%u  CPU=%u  page=%u\n",
	    (unsigned int)(__builtin_arm_rsr64("CurrentEL") >> 2),
	    (unsigned int)((hcr >> 34) & 1), (unsigned int)((hcr >> 27) & 1),
	    real_ncpus, pages);
	printf("  arm_vm_init stage=%u   crypto=%u   GIC=%u\n",
	    surface_m2_stage, surface_m2_crypto_stage, armcpu_gic_ready);
	printf("  CNTHP IRQ 26 count=%llu   CNTFRQ=%llu Hz\n", ticks, frequency);
	printf("  SURFACE M2 %s    stopped before root search\n", passed ? "PASS" : "FAIL");
	printf("============================================================\n");

	// No firmware calls, root device, reset, or persistent state. Keep the
	// screen available for a photo until the operator powers the device off.
	__asm__ volatile ("msr daifset, #15" ::: "memory");
	surface_m2_checkpoint = passed ? 1 : 2;
	__asm__ volatile ("dsb sy" ::: "memory");
	for (;;) {
		__asm__ volatile ("wfe");
	}
}
