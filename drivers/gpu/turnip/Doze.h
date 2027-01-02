/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-1.1.15. Who may use the GPU, and when the service's thread may take it down for a dark display (SurfaceTurnip.h, doze). Here because tests/gpu/doze.cpp goes through every order in which the steps
 * of several threads can follow each other, with this very code: where it says between(), another thread may come in.
 *
 *   Who has a job, or is at the GPU's tables, holds it from acquire() to release(). A GPU that sleeps is waited for, and the service's thread called.
 *   The service's thread says that it sleeps from now on, and only then looks whether anybody holds it. The other side counts itself first, and then looks. So at least one of the two sees the other.
 *   Who waits is counted for as long as he waits. A flag that is taken back when the next sleep begins would be lost: who had found the GPU asleep the last time and was held up since would lie down behind
 *   that, and nobody would know of him.
 *
 * IO, all without an object: between(); stopped(), the driver has ended; busy(), there is a job on a ring; pause(), a microsecond, and patience, how many of them; arm(event,ms), then sleep() or disarm(); and
 * wake(event). A wait ends by itself after MS, that for the GPU after belt: nothing here relies on it. */
#pragma once
#include <stdint.h>

template<class Io> struct Doze {
    uint32_t users=0,on=0,waiting=0;    /* who holds the GPU; it sleeps, or is about to; who waits for it */
    uint32_t wish=0;                    /* the service's thread is called, by these or for the clock (handed, hurry) */

    static uint32_t read(const uint32_t &v) {Io::between();return __atomic_load_n(&v,__ATOMIC_SEQ_CST);}
    static void store(uint32_t &v,uint32_t to) {Io::between();__atomic_store_n(&v,to,__ATOMIC_SEQ_CST);}
    static void count(uint32_t &v,uint32_t by) {Io::between();__atomic_add_fetch(&v,by,__ATOMIC_SEQ_CST);}

    /* On a thread that holds no lock of the core's, and not the service's while the GPU sleeps. False: the driver has ended, and nothing is held. */
    bool acquire()
    {
        for(bool waited=false;;) {
            count(users,1);
            /* In this order, for the end is said before everybody is roused: who finds it awake because of that sees the end as well. */
            const bool asleep=read(on),ended=Io::stopped();
            if(ended || !asleep) {
                if(waited)count(waiting,~0u);
                if(ended)release();
                return !ended;
            }
            release();
            if(!waited) {waited=true;count(waiting,1);}
            call();
            Io::arm(&on,Io::belt);
            if(read(on) && !Io::stopped())Io::sleep();else Io::disarm();
        }
    }
    void release() {count(users,~0u);}
    /* Whether acquire() would not have to wait. */
    bool awake() const {return !Io::stopped() && !read(on);}

    /* The service's thread. True: nobody has the GPU, and nobody gets it until rouse(). */
    bool begin()
    {
        if(Io::busy())return false;
        store(on,1);
        /* Who came before puts a job on a ring, in microseconds, and then there is one. */
        for(unsigned i=0;i<Io::patience && read(users);++i)Io::pause();
        if(!read(users) && !Io::busy())return true;
        rouse();
        return false;
    }
    /* Everybody goes on: the GPU is back, or the driver has ended. */
    void rouse() {store(on,0);Io::wake(&on);}
    bool wanted() const {return read(waiting);}
    /* Rests for MS at most. True: still nobody waits. */
    bool quiet(uint32_t ms)
    {
        if(wanted())return false;
        rest(ms);
        (void)called();
        return !wanted();
    }

    void call() {store(wish,1);Io::wake(&wish);}
    /* First the wait, then the look: who calls between the two ends it. */
    void rest(uint32_t ms) {Io::arm(&wish,ms);if(read(wish))Io::disarm();else Io::sleep();}
    /* Whether somebody has called, and nobody has taken note of it yet. */
    bool calling() const {return read(wish);}
    bool called() {Io::between();return __atomic_exchange_n(&wish,0u,__ATOMIC_SEQ_CST);}
};
