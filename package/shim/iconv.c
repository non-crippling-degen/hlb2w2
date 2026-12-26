// libiconv.so.2 for Linux: SDL's Linux build asks for GNU libiconv, whose work the system's own C library does
#include <iconv.h>

iconv_t libiconv_open(const char *to, const char *from) {
    return iconv_open(to, from);
}
size_t libiconv(iconv_t converter, char **in, size_t *inLeft, char **out, size_t *outLeft) {
    return iconv(converter, in, inLeft, out, outLeft);
}
int libiconv_close(iconv_t converter) {
    return iconv_close(converter);
}
