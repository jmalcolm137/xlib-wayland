/* Safe C contracts for the pixman region operations used by the shim. */
#include_next <pixman.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void pixman_region32_init(pixman_region32_t *region);
void pixman_region32_init_rect(pixman_region32_t *region,
                               int x, int y, unsigned int width,
                               unsigned int height);
pixman_bool_t pixman_region32_init_rects(pixman_region32_t *region,
                                         const pixman_box32_t *boxes,
                                         int count);
pixman_bool_t pixman_region32_not_empty(const pixman_region32_t *region);
pixman_bool_t pixman_region32_equal(const pixman_region32_t *region1,
                                    const pixman_region32_t *region2);
pixman_bool_t pixman_region32_contains_point(const pixman_region32_t *region,
                                             int x, int y,
                                             pixman_box32_t *_Nullable box);
void pixman_region32_fini(pixman_region32_t *region);
void pixman_region32_translate(pixman_region32_t *region, int x, int y);
pixman_bool_t pixman_region32_copy(pixman_region32_t *dest,
                                   const pixman_region32_t *source);
pixman_bool_t pixman_region32_intersect_rect(pixman_region32_t *dest,
                                             const pixman_region32_t *source,
                                             int x, int y,
                                             unsigned int width,
                                             unsigned int height);
pixman_bool_t pixman_region32_union_rect(pixman_region32_t *dest,
                                         const pixman_region32_t *source,
                                         int x, int y,
                                         unsigned int width,
                                         unsigned int height);
pixman_bool_t pixman_region32_union(pixman_region32_t *new_reg,
                                    const pixman_region32_t *reg1,
                                    const pixman_region32_t *reg2);
pixman_bool_t pixman_region32_intersect(pixman_region32_t *new_reg,
                                        const pixman_region32_t *reg1,
                                        const pixman_region32_t *reg2);
pixman_bool_t pixman_region32_subtract(pixman_region32_t *reg_d,
                                       const pixman_region32_t *reg_m,
                                       const pixman_region32_t *reg_s);
int pixman_region32_n_rects(const pixman_region32_t *region);
void pixman_region32_reset(pixman_region32_t *region,
                           const pixman_box32_t *box);
pixman_region_overlap_t pixman_region32_contains_rectangle(
    const pixman_region32_t *region, const pixman_box32_t *box);
void pixman_region32_clear(pixman_region32_t *region);
pixman_box32_t *pixman_region32_extents(const pixman_region32_t *region);
pixman_box32_t *pixman_region32_rectangles(const pixman_region32_t *region,
                                           int *n_rects);
#endif
