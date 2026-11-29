// newlib's lock calls, for malloc.c on the Mac. The test counts the depth.
#pragma once
struct _reent;
#define _REENT ((struct _reent*)0)
void __malloc_lock(struct _reent*);
void __malloc_unlock(struct _reent*);
