/* quant.c - see quant.h. */
#include "colour.h"
#include "planes.h"
#include "quant.h"

void layout_init(Layout *L, int rows, int cols, int nc, int colour, int levels, int filter)
{
    L->rows = rows;
    L->cols = cols;
    L->nc = nc;
    L->levels = levels;
    L->filter = filter;
    L->nbands = dwt_bands(cols, rows, levels, L->band);
    for (int b = 0; b < L->nbands; b++) L->gain[b] = dwt_gain(filter, L->band[b].level, L->band[b].orient);
    for (int c = 0; c < 3; c++)
        L->weight[c] = (nc == 3 && colour == COLOUR_ICT) ? colour_weight(c) : 1.0;
}

int default_levels(int w, int h)
{
    int l = 0, m = w > h ? w : h;
    while (m > LEVELS_MIN_LL && l < LEVELS_CAP && l < dwt_max_levels(w, h)) {
        m = (m + 1) / 2;
        l++;
    }
    return l;
}
