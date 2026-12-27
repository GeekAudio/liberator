#include <malloc/malloc.h>
#include <stdio.h>
static unsigned ticks;
void sample_tick(void) { ++ticks; }
int sample_heap(void) {
    static malloc_statistics_t last;
    malloc_statistics_t s;
    malloc_zone_statistics(NULL, &s);
    printf("calls=%u live_blocks=%u live_bytes=%zu",ticks,s.blocks_in_use,s.size_in_use);
    if(last.blocks_in_use)
        printf(" delta_blocks=%ld delta_bytes=%ld",(long)s.blocks_in_use-last.blocks_in_use,
               (long)s.size_in_use-(long)last.size_in_use);
    puts(""); fflush(stdout);
    last = s;
    return ticks == 300000 ? 0 : 1;
}
