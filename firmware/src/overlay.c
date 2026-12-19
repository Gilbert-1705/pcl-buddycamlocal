#include "overlay.h"

#include <string.h>

/* 5x7 digits, one byte per row, bit 4 = left column. */
static const uint8_t font[10][7] = {
	{ 0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e }, /* 0 */
	{ 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e }, /* 1 */
	{ 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f }, /* 2 */
	{ 0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e }, /* 3 */
	{ 0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02 }, /* 4 */
	{ 0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e }, /* 5 */
	{ 0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e }, /* 6 */
	{ 0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 7 */
	{ 0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e }, /* 8 */
	{ 0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c }, /* 9 */
};

static void box(uint8_t *y, uint8_t *uv, int stride, int x0, int y0, int w, int h, uint8_t luma)
{
	for (int r = 0; r < h; r++)
		memset(y + (long)(y0 + r) * stride + x0, luma, (size_t)w);
	if (!uv)
		return;
	/* neutral colour: U = V = 128, at half resolution */
	for (int r = y0 / 2; r < (y0 + h + 1) / 2; r++)
		memset(uv + (long)r * stride + (x0 & ~1), 128, (size_t)((w + 1) & ~1));
}

void overlay_text(uint8_t *y, uint8_t *uv, int width, int height, int stride, const char *text)
{
	int n = 0, scale, pad, cw, x, top;

	if (!y || !text || width < 64 || height < 64 || stride < width)
		return;
	for (const char *p = text; *p && n < 16; p++)
		n++;
	/* digits about 1/12 of the picture height */
	scale = height / 84;
	if (scale < 2)
		scale = 2;
	pad = 2 * scale;
	cw = 6 * scale; /* 5 columns and one of space */
	int bw = pad * 2 + n * cw - scale, bh = pad * 2 + 7 * scale;
	if (bw > width - 8)
		return;
	x = 8 & ~1;
	top = 8;
	box(y, uv, stride, x, top, bw, bh, 16);

	x += pad;
	for (int i = 0; i < n; i++, x += cw) {
		char c = text[i];
		if (c < '0' || c > '9')
			continue;
		for (int r = 0; r < 7; r++)
			for (int col = 0; col < 5; col++)
				if (font[c - '0'][r] & (0x10 >> col))
					box(y, NULL, stride, x + col * scale, top + pad + r * scale, scale, scale, 235);
	}
}
