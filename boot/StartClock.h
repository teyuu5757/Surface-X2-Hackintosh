// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.4. EFI. Where the time before the kernel goes, for its arguments: x2-time=LOADER,CHOSEN,LEFT in milliseconds. The clock of the machine
// counts from its reset. LOADER: the menu has loaded this driver, so all before is the firmware's; CHOSEN: the menu has ended; LEFT: the files are
// read and checked, and the firmware is about to be left. Nothing depends on it.
STATIC UINT64 mSurfaceLoaded;
STATIC UINT64 mSurfaceChosen;

STATIC UINT64
SurfaceClock (VOID)
{
  UINT64 Rate, Now;
  __asm__ volatile ("mrs %0, cntfrq_el0\n mrs %1, cntpct_el0" : "=r" (Rate), "=r" (Now));
  return Rate == 0 ? 0 : Now * 1000 / Rate;
}

STATIC VOID
SurfaceClockWord (CHAR8 *CommandLine, UINTN Size)
{
  UINTN At = AsciiStrLen (CommandLine);
  if (At + 48 < Size) { AsciiSPrint (CommandLine + At, Size - At, " x2-time=%lu,%lu,%lu", mSurfaceLoaded, mSurfaceChosen, SurfaceClock ()); }
}
