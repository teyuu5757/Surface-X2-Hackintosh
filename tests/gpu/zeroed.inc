// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU driver's Device is made of zeroed memory, and no constructor runs (SurfaceGPU::worker). So what its members begin with has to be zero, all of
// it, or be set before it is used. test_gpu.py puts in the types of its members and where they are from.
#include <cstdint>
#include <cstdio>
#include <cstring>
// headers

// Made by the compiler and not at run time, where the bytes between the members would be anything.
template<class T> constexpr T begins{};
template<class T> static bool zero(const char *name) {
    unsigned char memory[sizeof(T)];
    std::memcpy(memory,static_cast<const void *>(&begins<T>),sizeof(memory));
    for (size_t i=0;i<sizeof(memory);i++) if (memory[i]) {std::printf("%s begins with %u at byte %zu, which it does not have in the kernel\n",name,memory[i],i);return false;}
    return true;
}
struct AnyDevice;

int main()
{
    bool good=true;
    // types
    return !good;
}
