/* ASoC-lite overlay: the regmap and regcache calls sound/soc/sof reaches (census: declarations only, no implementation behind them). */
#ifndef NMX_ASOC_REGMAP_H
#define NMX_ASOC_REGMAP_H
#include <linux/types.h>
struct device;
struct regmap;
int regmap_read(struct regmap *, unsigned int, unsigned int *);
int regmap_write(struct regmap *, unsigned int, unsigned int);
int regmap_update_bits(struct regmap *, unsigned int, unsigned int, unsigned int);
int regcache_sync(struct regmap *);
int regcache_sync_region(struct regmap *, unsigned int min, unsigned int max);
void regcache_cache_only(struct regmap *, bool);
void regcache_mark_dirty(struct regmap *);
#endif
