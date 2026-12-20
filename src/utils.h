#ifndef UTILS_H
#define UTILS_H

#include <kernel.h>

extern char *g_base_dir_path;

extern unsigned int grad_table[128 * 128];

/* QTM SWIs */
#define QTM_LOAD        0x47E40
#define QTM_START       0x47E41
#define QTM_STOP        0x47E42
#define QTM_PAUSE       0x47E43
#define QTM_CLEAR       0x47E44
#define QTM_POS         0x47E46
#define QTM_PLAY_SAMPLE 0x47E54
#define QTM_SONG_STATUS 0x47E55

_kernel_oserror *qtm_load(const char *filename);
_kernel_oserror *qtm_select_tune(int tune);
_kernel_oserror *qtm_stop(void);
_kernel_oserror *qtm_play_sample(int sample, int channel, int note, int volume);

void setup_luts(void);

#define KEY_ESCAPE 112

/* letters */
#define KEY_Q 16
#define KEY_W 33
#define KEY_E 34
#define KEY_T 35
#define KEY_I 37
#define KEY_D 50
#define KEY_R 51
#define KEY_6 52
#define KEY_U 53
#define KEY_O 54
#define KEY_P 55
#define KEY_A 65
#define KEY_X 66
#define KEY_F 67
#define KEY_Y 68
#define KEY_J 69
#define KEY_K 70
#define KEY_S 81
#define KEY_C 82
#define KEY_G 83
#define KEY_H 84
#define KEY_N 85
#define KEY_L 86
#define KEY_Z 97
#define KEY_V 99
#define KEY_B 100
#define KEY_M 101


#define KEY_DASH 23
#define KEY_HYPHEN 23
#define KEY_MINUS 23
#define KEY_LEFT 25
#define KEY_SCROLLLOCK 31
#define KEY_PRINTSCREEN 32
#define KEY_DOWN 41
#define KEY_BREAK 44
#define KEY_TILDE 45
#define KEY_POUND 46
#define KEY_BACKSPACE 47
#define KEY_SQUAREBRACKETSTART 56
#define KEY_UP 57
#define KEY_INSERT 61
#define KEY_HOME 62
#define KEY_PAGEUP 63
#define KEY_CAPS 64
#define KEY_RETURN 73
#define KEY_NUMLOCK 77
#define KEY_PAGEDOWN 78
#define KEY_DOUBLEQUOTES 79
#define KEY_SEMICOLON 87
#define KEY_SQUAREBRACKETEND 88
#define KEY_DELETE 89
#define KEY_PLUS 93
#define KEY_EXTRA 94
#define KEY_TAB 96
#define KEY_SPACE 98
#define KEY_COMMA 102
#define KEY_PERIOD 103
#define KEY_SLASH 104
#define KEY_END 105
#define KEY_COPY 105
#define KEY_ESC 112
#define KEY_ESCAPE 112
#define KEY_BACKSLASH 120
#define KEY_RIGHT 121
#define KEY_LEFTLOGO 125
#define KEY_RIGHTLOGO 126
#define KEY_MENU 127

#endif /* UTILS_H */
