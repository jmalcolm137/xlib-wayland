/* Safe C contracts for the pixman region operations used by the shim. */
#include_next <pixman.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void pixman_region32_init(pixman_region32_t *region);
void pixman_region32_init_rect(pixman_region32_t *region,
                               int x, int y, unsigned int width,
                               unsigned int height);
void pixman_region32_fini(pixman_region32_t *region);
void pixman_region32_translate(pixman_region32_t *region, int x, int y);
pixman_bool_t pixman_region32_copy(pixman_region32_t *dest,
                                   const pixman_region32_t *source);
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
pixman_box32_t *pixman_region32_extents(const pixman_region32_t *region);
pixman_box32_t *pixman_region32_rectangles(const pixman_region32_t *region,
                                           int *n_rects);
#endif
