#ifndef INTRO_H
#define INTRO_H

/* Typed three-line text pages at the intro position; shared with the outro.
 * Update once per VSync tick; draw once per rendered frame, per bank. */
typedef struct intro_text_state
{
  const char *const *texts;
  unsigned int text_count;
  unsigned int text_index;
  unsigned int page_id;
  unsigned int revealed;
  unsigned int type_remaining;
  unsigned int hold_remaining;
} intro_text_state_t;

typedef struct intro_text_draw_state
{
  unsigned int page_id;
  unsigned int revealed;
  unsigned int colour_index;
  unsigned int line_offset;
  unsigned int cursor_offset;
} intro_text_draw_state_t;

/* draw_states holds one entry per screen bank. */
void intro_text_init(intro_text_state_t *state,
                     intro_text_draw_state_t *draw_states,
                     const char *const *texts, unsigned int text_count);
void intro_update_text(intro_text_state_t *state);
void intro_draw_text(const intro_text_state_t *state,
                     intro_text_draw_state_t *draw_state);

int intro_run(void);

#endif /* INTRO_H */
