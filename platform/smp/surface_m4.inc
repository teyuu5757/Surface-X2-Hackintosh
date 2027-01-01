// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included only in the Surface 2076 M4 DEVELOPMENT profile, before PID 1.
#include <sys/sysctl.h>
#include <kern/processor.h>
#include <machine/machine_routines.h>

#define M4_MAX 12
#define M4_READ(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
extern volatile uint32_t armcpu_smp_running, armcpu_smp_step[], armcpu_smp_seen_mpidr[];
extern volatile int32_t armcpu_smp_psci_rc[];
extern volatile uint32_t armcpu_core_timer[], armcpu_core_sgi[], armcpu_smp_fail[];
extern unsigned int real_ncpus, vm_page_free_count, vm_pages_count;
extern uint32_t processor_avail_count;
extern unsigned long gPhysBase;
/* OSFMK-private declarations for this statically linked DEVELOPMENT kernel. */
extern processor_t processor_array[MAX_CPUS];
extern processor_t thread_bind(processor_t);
extern uint64_t real_avail_end;
volatile unsigned int surface_m4_stage, surface_m4_work[M4_MAX], surface_m4_ipi[M4_MAX];
volatile unsigned int surface_m4_ticks[M4_MAX], surface_m4_sgi[M4_MAX];
static unsigned int surface_m4_count;
static int surface_m4_result;
SYSCTL_INT(_kern, OID_AUTO, surface_m4, CTLFLAG_RD | CTLFLAG_LOCKED,
    &surface_m4_result, 0, "M4 successful configuration (MiB << 8 | CPUs), or zero");

static void
surface_m4_receive(void *context)
{
	unsigned target = (unsigned)(uintptr_t)context - 1;
	if (target < M4_MAX && ml_get_cpu_number_local() == target) {
		(void)__atomic_add_fetch(&surface_m4_ipi[target], 1u, __ATOMIC_RELEASE);
	}
}

static void
surface_m4_worker(void *context, __unused wait_result_t result)
{
	const unsigned i = (unsigned)(uintptr_t)context - 1;
	const unsigned next = (i + 1) % surface_m4_count;
	processor_t prev = thread_bind(processor_array[i]);
	thread_block(THREAD_CONTINUE_NULL);
	uint64_t mpidr = __builtin_arm_rsr64("MPIDR_EL1") & 0xff00ffffffULL;
	uint64_t hcr = __builtin_arm_rsr64("HCR_EL2");
	const uint64_t host = (1ULL << 34) | (1ULL << 31) | (1ULL << 27);
	uint64_t deadline;
	clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
	if (ml_get_cpu_number_local() != i || (armcpu_smp_seen_mpidr[i] & 0xffffff) != mpidr ||
	    __builtin_arm_rsr64("CurrentEL") != 8 || (hcr & (host | 1)) != host ||
	    cpu_xcall(next, surface_m4_receive, (void *)(uintptr_t)(next + 1)) != KERN_SUCCESS) {
		goto done;
	}
	// Busy only until two real local timer interrupts have arrived. Leave
	// interrupts and preemption enabled so remote xcalls can run throughout.
	while (M4_READ(&armcpu_core_timer[i]) - surface_m4_ticks[i] < 2 &&
	    mach_absolute_time() < deadline) {
		__asm__ volatile("yield");
	}
	if (M4_READ(&armcpu_core_timer[i]) - surface_m4_ticks[i] >= 2 &&
	    ml_get_cpu_number_local() == i) {
		__atomic_store_n(&surface_m4_work[i], 1u, __ATOMIC_RELEASE);
	}
done:
	thread_bind(prev);
	thread_terminate(current_thread());
}

static void
surface_m4_wait_tick(void)
{
	if (assert_wait_timeout((event_t)&surface_m4_count, THREAD_UNINT, 10, NSEC_PER_MSEC) == THREAD_WAITING) {
		thread_block(THREAD_CONTINUE_NULL);
	}
}

static bool
surface_m4_online(unsigned n)
{
	if (M4_READ(&real_ncpus) != n || M4_READ(&armcpu_smp_running) + 1 != n ||
	    M4_READ(&processor_avail_count) != n) {
		return false;
	}
	for (unsigned i = 0; i < n; ++i) {
		if (!M4_READ(&armcpu_core_sgi[i])) {
			return false;
		}
	}
	return true;
}

static void
surface_m4_check(void)
{
	unsigned n = 0, gib = 0;
	char tag[4] = {0};
	surface_m4_stage = 1;
	if (!PE_parse_boot_argn("cpus", &n, sizeof(n)) ||
	    !PE_parse_boot_argn("m4-gib", &gib, sizeof(gib)) ||
	    !PE_parse_boot_argn("surface-m4", tag, sizeof(tag)) || tag[1] ||
	    tag[0] < 'a' || tag[0] > 'f' ||
	    n != (tag[0] <= 'b' ? 2u : tag[0] == 'c' ? 8u : M4_MAX) ||
	    gib != (tag[0] <= 'd' ? 4u : tag[0] == 'e' ? 8u : 12u)) {
		printf("Surface M4: bad configuration\n");
		return;
	}
	// BSD root discovery can finish before IOKit has registered all CPU
	// nubs. Sleep between checks so the registration threads can progress.
	// Every core must join the scheduler and take its startup SGI.
	unsigned waited = 0;
	while (!surface_m4_online(n) && waited < 500) {
		surface_m4_wait_tick();
		waited++;
	}
	if (waited) {
		printf("M4 CPU startup: registered=%u available=%u polls=%u\n",
		    M4_READ(&real_ncpus), M4_READ(&processor_avail_count), waited);
	}
	// 27.3-0.8.1: macOS has a little more than the largest of these tests.
	uint64_t bytes = (uint64_t)gib << 30;
	unsigned mib = 0;
	if (tag[0] == 'f' && PE_parse_boot_argn("m4-mib", &mib, sizeof(mib)) && mib == 13310) {
		bytes = (uint64_t)mib << 20;
	}
	extern uint32_t surface_pages_asked;	// osfmk/arm/arm_init.c (kernel/patches/surface-desktop/0038)
	printf("Surface: pages of %u KB%s\n", (unsigned)(PAGE_SIZE >> 10),
	    surface_pages_asked != 0 && surface_pages_asked != 4 && surface_pages_asked != 16 ? ", for surface-pages is neither 4 nor 16" : "");
	printf("M4-%s RAM [%llx,%llx) pages=%u free=%u CPUs=%u/%u\n",
	    tag, (uint64_t)gPhysBase, real_avail_end, vm_pages_count, vm_page_free_count, M4_READ(&real_ncpus), n);
	if (!surface_m4_online(n) || ml_get_max_cpu_number() + 1 != (int)n ||
	    surface_m2_root_stage != 4 ||
	    real_avail_end <= gPhysBase || real_avail_end - gPhysBase != bytes ||
	    max_mem != bytes || ptoa_64(vm_pages_count) <= (uint64_t)(gib - 1) << 30 || !vm_page_free_count ||
	    ptoa_64(vm_pages_count) > bytes || vm_page_free_count > vm_pages_count) {
		printf("M4 incomplete startup: APs=%u root=%u MiB=%llu\n",
		    M4_READ(&armcpu_smp_running), surface_m2_root_stage, (uint64_t)(max_mem >> 20));
		return;
	}
	surface_m4_stage = 2;
	surface_m4_count = n;
	for (unsigned i = 0; i < n; ++i) {
		uint32_t aff = armcpu_smp_seen_mpidr[i] & 0xffffff;
		int cluster = tag[0] != 'a' && i >= n / 2;
		if (armcpu_smp_step[i] != 7 || armcpu_smp_fail[i] || armcpu_smp_psci_rc[i] ||
		    ml_get_cpu_number(aff) != (int)i || ml_get_cluster_number(aff) != cluster ||
		    !processor_array[i]) {
			printf("M4 CPU %u aff=%x step=%u fail=%u rc=%d cluster=%d\n", i, aff,
			    armcpu_smp_step[i], armcpu_smp_fail[i], armcpu_smp_psci_rc[i], ml_get_cluster_number(aff));
			return;
		}
		surface_m4_ticks[i] = M4_READ(&armcpu_core_timer[i]);
		surface_m4_sgi[i] = M4_READ(&armcpu_core_sgi[i]);
	}
	surface_m4_stage = 3;
	for (unsigned i = 0; i < n; ++i) {
		thread_t t;
		if (kernel_thread_start(surface_m4_worker, (void *)(uintptr_t)(i + 1), &t) != KERN_SUCCESS) {
			printf("M4 cannot start worker %u\n", i);
			return;
		}
		thread_deallocate(t);
	}
	unsigned completed = 0;
	for (unsigned attempt = 0; attempt < 300; ++attempt) {
		completed = 0;
		for (unsigned i = 0; i < n; ++i) {
			if (M4_READ(&surface_m4_work[i]) == 1 && M4_READ(&surface_m4_ipi[i]) == 1 &&
			    M4_READ(&armcpu_core_sgi[i]) != surface_m4_sgi[i]) {
				completed++;
			}
		}
		if (completed == n) { break; }
		surface_m4_wait_tick();
	}
	for (unsigned i = 0; i < n; ++i) {
		printf("M4 cpu%02u aff=%06x timer+%u sgi+%u ipi=%u work=%u\n", i,
		    armcpu_smp_seen_mpidr[i] & 0xffffff, M4_READ(&armcpu_core_timer[i]) - surface_m4_ticks[i],
		    M4_READ(&armcpu_core_sgi[i]) - surface_m4_sgi[i], M4_READ(&surface_m4_ipi[i]),
		    M4_READ(&surface_m4_work[i]));
	}
	if (completed == n) {
		surface_m4_result = (int)((gib << 18) | n);
		surface_m4_stage = 4;
	}
	printf("M4-%s EL2 VHE timer + IPI + bound work: %u/%u\n", tag, completed, n);
}
