#pragma once
#include "venom_guest_std.h"
typedef struct { long long b[2]; } venom_jmp_slot;
typedef venom_jmp_slot jmp_buf[16];
[[noreturn]] void longjmp(jmp_buf, int);
namespace std { [[noreturn]] void abort(); }
