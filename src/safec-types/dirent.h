/* Safe C contracts for directory scanning. */
#include_next <dirent.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int scandir(const char *__null_terminated dirp,
            struct dirent **_Nullable *namelist,
            int (*filter)(const struct dirent *),
            int (*compar)(const struct dirent **, const struct dirent **));
int alphasort(const struct dirent **a, const struct dirent **b);
#endif
