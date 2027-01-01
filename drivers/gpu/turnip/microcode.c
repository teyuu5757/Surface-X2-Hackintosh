/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors */
/* What the Surface's command processor does with the start's own CP_ME_INIT and its list of registers (SurfaceTurnip.cpp, X285Lists.h). It
 * is a processor with a program of its own, gen80100_sqe.fw, and that program is run here on a Mac, in the emulator of its instruction set that
 * is a part of Mesa (src/freedreno/qrisc). build.py microcode builds this and names the places in the program that it needs. The program is
 * Qualcomm's: neither it nor its listing may be put into this repository.
 *
 * The question was why a switch of rings lost 41 registers up to 27.3-0.2.8. Answer: CP_ME_INIT looks at the control register 0x0a4 first, a
 * bit for each level of commands, the ring being level 0. Without the bit it reads nothing of the packet, so the list's address stays 0, and
 * the routine that every switch calls to put the registers back finds nothing to do. The program gives 0x0a4 no first value, so that comes from the
 * hardware: by the name of the bit from RBPRIVLEVEL of CP_APRIV_CNTL. That last step is inferred; the Surface's journal tells (level=). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qrisc/emu.h"
#include "qrisc/util.h"

int gpuver;
/* The list as NativeAdrenoPwrup lays it out, each entry with a value of its own; WANT: pipe, register and value of what a switch has to put back. */
unsigned makeList(uint32_t *list,uint32_t *want,unsigned *wants);

enum {ListAt=0x301000,Level=0x0a4,Kept=0x401,Back=0x7f00,MostSteps=200000};
static struct emu emu;

static void begin(unsigned pc)
{
   emu.gpr_regs.pc=pc;
   emu.waitin=false;
   emu.branch_target=0;
   emu.quiet=emu.run_mode=true;
   emu.gpumem_written=~0;
}

int main(int argc,char **argv)
{
   /* The firmware; the end of CP_ME_INIT; the routine. Both as Mesa's listing numbers them. */
   if(argc!=4)return 2;
   const unsigned end=strtoul(argv[2],0,10),routine=strtoul(argv[3],0,10);
   FILE *file=fopen(argv[1],"rb");
   if(!file)return 2;
   static uint32_t image[0x20000];
   const size_t words=fread(image,4,0x10000,file);
   fclose(file);
   emu.instrs=image+1;emu.sizedwords=words-1;emu.processor=EMU_PROC_SQE;
   emu.fw_id=qrisc_get_fwid(image[1]);
   if(words<0x1000 || qrisc_util_init(emu.fw_id,&gpuver,false) || gpuver!=8)return 2;
   emu_init(&emu,NULL);
   emu.gpumem_written=~0;
   emu_run_bootstrap(&emu);                             /* its own start, which also fills the table of packets */
   const unsigned init=emu.jmptbl[0x48];

   EMU_SQE_REG(SP);EMU_SQE_REG(STACK0);EMU_CONTROL_REG(APERTURE_CNTL);
   static uint32_t list[1024],want[3*256],seen[3*512];
   unsigned wants=0,bad=0;
   const unsigned size=makeList(list,want,&wants);
   for(unsigned privilege=0;privilege<2;++privilege) {
      for(unsigned r=0;r<3;++r)emu_set_control_reg(&emu,Kept+r,0);
      emu_set_control_reg(&emu,Level,privilege);
      static const uint32_t payload[7]={0x14b,3,0x20000000,2,ListAt,0,0x80000000};      /* SurfaceTurnip.cpp, Init */
      for(uint32_t rest;emu.roq.count;)emu_queue_pop(&emu.roq,&rest);
      for(unsigned i=0;i<7;++i)emu_queue_push(&emu.roq,payload[i]);
      emu.gpr_regs.val[1]=0x70c80007;emu.gpr_regs.val[0x12]=0;                          /* the packet, and level 0 */
      emu_set_gpr_reg(&emu,REG_REM,7);
      begin(init);
      unsigned steps=0;
      while(emu.gpr_regs.pc!=end && steps++<MostSteps)emu_step(&emu);
      const uint32_t kept[3]={emu_get_control_reg(&emu,Kept),emu_get_control_reg(&emu,Kept+1),emu_get_control_reg(&emu,Kept+2)};
      printf("%s privilege: CP_ME_INIT keeps the list as %x %x %x\n",privilege?"with":"without",kept[0],kept[1],kept[2]);

      /* The routine, called as a switch calls it: 9 in its third temporary register, 0x0a. */
      for(unsigned i=0;i<size;++i) {emu.gpumem_written=~0;emu_mem_write_dword(&emu,ListAt+4*i,list[i]);}
      emu.gpr_regs.val[0x0a]=9;
      emu_set_sqe_reg(&emu,emu_reg_offset(&STACK0),Back);
      emu_set_reg32(&emu,&SP,1);
      begin(routine);
      unsigned written=0,back=0;
      for(steps=0;emu.gpr_regs.pc!=Back && steps<MostSteps;++steps) {
         BITSET_ZERO(emu.gpu_regs.written);
         emu.run_mode=true;
         emu_step(&emu);
         unsigned r;
         BITSET_FOREACH_SET(r,emu.gpu_regs.written,EMU_NUM_GPU_REGS)if(written<512) {
            seen[written*3]=emu_get_control_reg(&emu,emu_reg_offset(&APERTURE_CNTL)+1)>>12&15;     /* that of a switch */
            seen[written*3+1]=r;seen[written*3+2]=emu.gpu_regs.val[r];
            ++written;
         }
      }
      for(unsigned i=0;i<wants;++i)for(unsigned k=0;k<written;++k)
         if(seen[k*3+1]==want[i*3+1] && seen[k*3+2]==want[i*3+2] && (!want[i*3] || seen[k*3]==want[i*3])) {++back;break;}
      const uint32_t turn=emu_mem_read_dword(&emu,ListAt+8);
      printf("  a switch then writes %u registers, %u of the %u it has to put back; the third word of the lock is %u\n",written,back,wants,turn);
      bad+=steps==MostSteps || back!=(privilege?wants:0) || written!=back || turn!=privilege || kept[0]!=(privilege?ListAt:0) ||
         kept[2]!=(privilege?0xc0000000:0);
   }
   puts(bad?"FAILED: the program does not do what SurfaceTurnip.h says":"PASS the ring's privilege is what the list depends on");
   return bad!=0;
}

/* Of Mesa's own tool, for its listing only. */
void print_control_reg(uint32_t id) {(void)id;}
void print_pipe_reg(uint32_t id) {(void)id;}
void print_sqe_reg(uint32_t id) {(void)id;}
