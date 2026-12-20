#include <kernel.h>
#include <stdint.h>
#include <math.h>
#include "utils.h"
#include "math3d.h"

unsigned int grad_table[128 * 128];
fix one_over_table[ONEOVERTABLE_SIZE];
fix sine_table[SINETABLE_SIZE];

_kernel_oserror *qtm_load(const char *filename)
{
    _kernel_swi_regs regs;

    /* QTM stops and frees the previous song before allocating its replacement. */
    regs.r[0] = (int)filename;
    regs.r[1] = 0;
    return _kernel_swi(QTM_LOAD, &regs, &regs);
}

_kernel_oserror *qtm_select_tune(int tune)
{
    _kernel_swi_regs regs;
    _kernel_oserror *error;

    error = _kernel_swi(QTM_STOP, &regs, &regs);
    if (error != 0)
        return error;

    regs.r[0] = tune;
    regs.r[1] = 0;
    error = _kernel_swi(QTM_POS, &regs, &regs);
    if (error != 0)
        return error;

    return _kernel_swi(QTM_START, &regs, &regs);
}

_kernel_oserror *qtm_stop(void)
{
    _kernel_swi_regs regs;
    return _kernel_swi(QTM_STOP, &regs, &regs);
}

_kernel_oserror *qtm_play_sample(int sample, int channel, int note, int volume)
{
    _kernel_swi_regs regs;

    regs.r[0] = channel;
    regs.r[1] = sample;
    regs.r[2] = note;
    regs.r[3] = volume;

    return _kernel_swi(QTM_PLAY_SAMPLE, &regs, &regs);
}


void setup_luts(void)
{
    uint32_t *ptr = (uint32_t *)grad_table;
    int x, y, a, i;

    for (x = 0; x < 128; ++x)
    {
        for (y = 0; y < 128; ++y)
        {
            uint32_t r3 = 320u << 16;
            uint32_t r4 = (uint32_t)y;
            uint32_t r5 = (uint32_t)x;

            for (a = 23; a >= 4; --a)
            {
                r4 <<= 1;
                if (r4 >= (r5 << 8))
                {
                    r4 -= (r5 << 8);
                    r3 += 1u << a;
                }
            }

            *ptr++ = r3;
        }
    }

    for (i = 0; i < 1024; ++i)
    {
        const float angle = ((float)i * 6.28318530718f) / 1024.0f;
        sine_table[i] = float2fix(sinf(angle));
        one_over_table[i] = (i == 0) ? float2fix(1.f) : float2fix(1.f / i);
    }
}
