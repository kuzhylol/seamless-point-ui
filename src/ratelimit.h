#ifndef SP_RATELIMIT_H
#define SP_RATELIMIT_H

#include <stdbool.h>
#include <stdint.h>

// True at most once per period ms, *last holds the time it last returned true (0 = never)
static inline bool log_due(uint32_t *last, uint32_t now, uint32_t period)
{
    if (*last && now - *last < period)
        return false;
    *last = now ? now : 1;
    return true;
}

#endif /* SP_RATELIMIT_H */
