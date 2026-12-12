/* Renders a red layer through the installed C API (also built through pkg-config). */
#include <stdio.h>
#include <stdlib.h>

#include "lmb/c_api.h"

int main(void) {
    unsigned char red[4 * 4 * 4];
    unsigned char out[8 * 8 * 4];
    int i;
    lmb_box* box;
    for (i = 0; i < 4 * 4; ++i) {
        red[i * 4 + 0] = 0;
        red[i * 4 + 1] = 0;
        red[i * 4 + 2] = 255;
        red[i * 4 + 3] = 255;
    }
    box = lmb_box_create();
    lmb_box_set_viewport_size(box, 8, 8);
    if (!lmb_layer_set_image(lmb_layers_add(box), red, 4, 4, 16) || lmb_box_render(box, out, 8, 8, 32) != 0) {
        printf("render failed\n");
        return 1;
    }
    if (out[(4 * 8 + 4) * 4 + 2] != 255) {
        printf("unexpected pixel\n");
        return 1;
    }
    printf("c ok (%s)\n", lmb_version());
    lmb_box_destroy(box);
    return 0;
}
