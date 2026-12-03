#ifndef CPP_STRINGS_H
#define CPP_STRINGS_H

#include <stddef.h>

const char *cpp_string_cstr(const void *cpp_string_obj);

size_t cpp_string_size(const void *cpp_string_obj);

#endif /* CPP_STRINGS_H */
