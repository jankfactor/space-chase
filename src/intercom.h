#ifndef INTERCOM_H
#define INTERCOM_H

#define INTERCOM_MAX_MESSAGES 10
#define INTERCOM_PRIORITY 1

void intercom_reset(void);
void intercom_clear_messages(void);
int intercom_queue_message(const char *text, unsigned int hold_ticks,
                           int priority);
void intercom_update(unsigned int elapsed_ticks);
void intercom_draw(unsigned char *screen);
int intercom_is_complete(void);

#endif /* INTERCOM_H */
