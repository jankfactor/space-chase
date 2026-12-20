#include <stdint.h>

void draw_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg);
void draw_text_opaque(uint8_t *fb, int x, int y, const char *s,
					  uint8_t fg);
void draw_text_char_opaque(uint8_t *dst, char c, uint8_t fg);
