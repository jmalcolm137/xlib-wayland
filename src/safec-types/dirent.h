/* Safe C contracts for directory scanning. */
#include_next <dirent.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int scandir(const char *__null_terminated dirp,
            struct dirent **_Nullable *namelist,
            int (*filter)(const struct dirent *),
            int (*compar)(const struct dirent **, const struct dirent **));
int alphasort(const struct dirent **a, const struct dirent **b);
DIR *_Nullable opendir(const char *__null_terminated name _Noescape);
struct dirent *_Nullable readdir(DIR *dirp);
int closedir(DIR *dirp);
#endif
