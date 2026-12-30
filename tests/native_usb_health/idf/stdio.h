#pragma once
#include_next <stdio.h>
// MinGW lacks the selected target newlib's nonblocking FILE lock API.
extern "C" int ftrylockfile(FILE*);
extern "C" void funlockfile(FILE*);
