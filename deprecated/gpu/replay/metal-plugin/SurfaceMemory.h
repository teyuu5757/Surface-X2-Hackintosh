// SPDX-License-Identifier: GPL-2.0-or-later
// Guoguang's X1ESurfaceFence.h (eaa3489) tracks writers by the physical
// address of a surface, whoever mapped it. User space has no such address.
// Use the kernel's VM object and offset instead: a second mapping of the
// same pages keeps both, and a private copy gets another object.
#pragma once
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <vector>
namespace surface29 {
struct Memory {
    struct Piece { uint64_t at,size,object,offset; };
    std::vector<Piece> pieces;
    bool known=true;
    void add(const void *pointer,uint64_t size) {
        uint64_t at=(uint64_t)pointer;
        if (!at || !size || at+size<at) {known=false;return;}
        const uint64_t end=at+size;
        natural_t depth=0;
        for (unsigned step=0;known && at<end;step++) {
            mach_vm_address_t base=at;
            mach_vm_size_t length=0;
            vm_region_submap_info_data_64_t info{};
            mach_msg_type_number_t count=VM_REGION_SUBMAP_INFO_COUNT_64;
            // Holes, an older kernel record, and fragmented ranges all
            // count as unknown. The caller must then keep encoder order.
            if (step==64 || mach_vm_region_recurse(mach_task_self(),&base,&length,&depth,
                    (vm_region_recurse_info_t)&info,&count)!=KERN_SUCCESS || !length ||
                base>at || count<VM_REGION_SUBMAP_INFO_V2_COUNT_64) {known=false;break;}
            if (info.is_submap) {++depth;continue;}
            const uint64_t part=std::min<uint64_t>(end,base+length)-at;
            pieces.push_back({at,part,info.object_id_full,info.offset+(at-base)});
            at+=part;
        }
    }
    // No object yet means that nothing else maps the pages. Only the
    // same address can then reach them, so addresses are compared too.
    bool separate(const Memory &other) const {
        if (!known || !other.known) return false;
        auto meet=[](uint64_t a,uint64_t n,uint64_t b,uint64_t m) {return a<b ? b-a<n:a-b<m;};
        for (auto &a:pieces) for (auto &b:other.pieces)
            if (meet(a.at,a.size,b.at,b.size) ||
                (a.object && a.object==b.object && meet(a.offset,a.size,b.offset,b.size))) return false;
        return true;
    }
};
} // namespace surface29
