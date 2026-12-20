#include <stdlib.h>

#include "intercom.h"
#include "font.h"
#include "utils.h"


#define INTERCOM_TEXT_X 5
#define INTERCOM_TEXT_Y 246
#define INTERCOM_CHAR_ADVANCE 5
#define INTERCOM_MAX_CHARS 63
#define INTERCOM_COLOUR 99
#define INTERCOM_SCREEN_STRIDE 320
#define INTERCOM_TYPE_TICKS 2

typedef struct intercom_message
{
  const char *text;
  unsigned int hold_remaining;
  unsigned int id;
  unsigned short length;
  unsigned short revealed;
} intercom_message_t;

typedef struct intercom_draw_state
{
  unsigned int message_id;
  unsigned short revealed;
} intercom_draw_state_t;

static intercom_message_t g_messages[INTERCOM_MAX_MESSAGES];
static intercom_draw_state_t g_draw_state[2];
static unsigned int g_next_message_id = 1;
static unsigned int g_type_ticks;
static unsigned char g_message_head;
static unsigned char g_message_count;
static unsigned char g_draw_bank;

static unsigned char intercom_advance_index(unsigned char index)
{
  ++index;
  if (index == INTERCOM_MAX_MESSAGES)
    index = 0;
  return index;
}

static void intercom_clear_chars(unsigned char *screen,
                                 unsigned short char_count)
{
  unsigned char *line;
  unsigned int width;
  int x;
  int y;

  width = (unsigned int)char_count * INTERCOM_CHAR_ADVANCE;
  line = screen + INTERCOM_TEXT_Y * INTERCOM_SCREEN_STRIDE +
         INTERCOM_TEXT_X;

  for (y = 0; y < 8; ++y)
  {
    for (x = 0; x < (int)width; ++x)
      line[x] = 0;
    line += INTERCOM_SCREEN_STRIDE;
  }
}

static void intercom_draw_chars(unsigned char *screen, const char *text,
                                unsigned short first, unsigned short last)
{
  unsigned char *cursor;
  unsigned short i;

  cursor = screen + INTERCOM_TEXT_Y * INTERCOM_SCREEN_STRIDE +
           INTERCOM_TEXT_X + first * INTERCOM_CHAR_ADVANCE;

  for (i = first; i < last; ++i)
  {
    draw_text_char_opaque(cursor, text[i], INTERCOM_COLOUR);
    cursor += INTERCOM_CHAR_ADVANCE;
  }
}

static void intercom_remove_current(void)
{
  g_message_head = intercom_advance_index(g_message_head);
  --g_message_count;
  g_type_ticks = 0;
}

void intercom_reset(void)
{
  g_message_head = 0;
  g_message_count = 0;
  g_type_ticks = 0;
  g_draw_bank = 0;
  g_draw_state[0].message_id = 0;
  g_draw_state[0].revealed = 0;
  g_draw_state[1].message_id = 0;
  g_draw_state[1].revealed = 0;
}

void intercom_clear_messages(void)
{
  g_message_head = 0;
  g_message_count = 0;
  g_type_ticks = 0;
}

int intercom_queue_message(const char *text, unsigned int hold_ticks,
                           int priority)
{
  intercom_message_t *message;
  unsigned int length;
  unsigned char index;

  if (text == 0 || g_message_count == INTERCOM_MAX_MESSAGES)
    return 0;

  length = 0;
  while (length < INTERCOM_MAX_CHARS && text[length] != '\0')
    ++length;

  if (length == 0 || text[length] != '\0')
    return 0;

  if (priority)
  {
    if (g_message_head == 0)
      index = INTERCOM_MAX_MESSAGES - 1;
    else
      index = g_message_head - 1;
    g_message_head = index;
    g_type_ticks = 0;
  }
  else
  {
    if (g_message_count == 0)
      g_type_ticks = 0;
    index = g_message_head + g_message_count;
    if (index >= INTERCOM_MAX_MESSAGES)
      index -= INTERCOM_MAX_MESSAGES;
  }

  message = &g_messages[index];
  message->text = text;
  message->hold_remaining = hold_ticks;
  message->id = g_next_message_id++;
  if (g_next_message_id == 0)
    g_next_message_id = 1;
  message->length = (unsigned short)length;
  message->revealed = 0;
  ++g_message_count;

  return 1;
}

void intercom_update(unsigned int elapsed_ticks)
{
  intercom_message_t *message;

  while (elapsed_ticks != 0 && g_message_count != 0)
  {
    message = &g_messages[g_message_head];
    if (message->revealed < message->length)
    {
      if (rand() % 4 == 0)
      {
        qtm_play_sample(2, -1, 60 + rand() % 4, 16);
      }

      g_type_ticks += elapsed_ticks;
      if (g_type_ticks < INTERCOM_TYPE_TICKS)
        return;

      g_type_ticks -= INTERCOM_TYPE_TICKS;
      ++message->revealed;
      return;
    }

    if (elapsed_ticks < message->hold_remaining)
    {
      message->hold_remaining -= elapsed_ticks;
      return;
    }

    elapsed_ticks -= message->hold_remaining;
    intercom_remove_current();
  }
}

void intercom_draw(unsigned char *screen)
{
  intercom_draw_state_t *draw_state;
  intercom_message_t *message;

  draw_state = &g_draw_state[g_draw_bank];
  g_draw_bank ^= 1;

  if (g_message_count == 0)
  {
    if (draw_state->message_id != 0)
    {
      intercom_clear_chars(screen, draw_state->revealed);
      draw_state->message_id = 0;
      draw_state->revealed = 0;
    }
    return;
  }

  message = &g_messages[g_message_head];
  if (draw_state->message_id != message->id)
  {
    if (draw_state->message_id != 0)
      intercom_clear_chars(screen, draw_state->revealed);
    draw_state->message_id = message->id;
    draw_state->revealed = 0;
  }

  if (draw_state->revealed < message->revealed)
  {
    intercom_draw_chars(screen, message->text, draw_state->revealed,
                        message->revealed);
    draw_state->revealed = message->revealed;
  }
}

int intercom_is_complete(void)
{
  return g_message_count == 0 &&
         g_draw_state[0].message_id == 0 &&
         g_draw_state[1].message_id == 0;
}
