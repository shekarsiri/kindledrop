/* What the covers' code offers the other files. */
#ifndef KINDLE_DETAILS_H
#define KINDLE_DETAILS_H
#include <stdint.h>
/* Keeps a book's saved cover for its new key after it moved, with the titles the window showed. */
void kc_carry(uint64_t from, uint64_t to, const char *title, const char *author, const char *series, uint32_t number);
#endif
