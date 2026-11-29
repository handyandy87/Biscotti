// BISCOTTI_DEPRECATED in front of a function, a class and a member. Built as it is, nothing
// deprecated is used; with BISCOTTI_USE_DEPRECATED the call warns, and -Werror makes that a
// failure.

#include "BiscottiVersion.h"

BISCOTTI_DEPRECATED("use newCall") int oldCall();
int newCall();

class BISCOTTI_DEPRECATED("use New") Old { };

struct Pair {
    BISCOTTI_DEPRECATED("use second") int first;
    int second;
};

int main()
{
#ifdef BISCOTTI_USE_DEPRECATED
    return oldCall();
#else
    Pair pair { };
    return newCall() + pair.second;
#endif
}
