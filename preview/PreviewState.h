/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pure, host-testable state. Its only activation outcomes are RAM changes. */
#ifndef SHENG_PREVIEW_STATE_H
#define SHENG_PREVIEW_STATE_H

#define SHENG_PREVIEW_OS_COUNT  2U
#define SHENG_PREVIEW_LANG_SLOT 2U
#define SHENG_PREVIEW_SLOTS     3U
#define SHENG_PREVIEW_NO_ACK    3U

enum sheng_preview_action {
  SHENG_PREVIEW_NONE, SHENG_PREVIEW_PREV, SHENG_PREVIEW_NEXT, SHENG_PREVIEW_ACTIVATE
};

struct sheng_preview_state {
  unsigned int selected, lang, acknowledged;
};

static inline void sheng_preview_init(struct sheng_preview_state *s)
{
  s->selected = 0U;
  s->lang = 1U; /* Chinese by default; never persisted. */
  s->acknowledged = SHENG_PREVIEW_NO_ACK;
}

/* UEFI SimpleTextInput scan codes; sheng volume +/- supplies Up/Down, power supplies CR. */
static inline enum sheng_preview_action sheng_preview_decode_key(unsigned int scan, unsigned int unicode)
{
  if (scan == 1U || scan == 4U)
    return SHENG_PREVIEW_PREV;
  if (scan == 2U || scan == 3U)
    return SHENG_PREVIEW_NEXT;
  if (scan == 0U && unicode == 13U)
    return SHENG_PREVIEW_ACTIVATE;
  return SHENG_PREVIEW_NONE;
}

static inline int sheng_preview_step(struct sheng_preview_state *s, enum sheng_preview_action action)
{
  switch (action) {
  case SHENG_PREVIEW_PREV:
    s->selected = (s->selected + SHENG_PREVIEW_SLOTS - 1U) % SHENG_PREVIEW_SLOTS;
    return 1;
  case SHENG_PREVIEW_NEXT:
    s->selected = (s->selected + 1U) % SHENG_PREVIEW_SLOTS;
    return 1;
  case SHENG_PREVIEW_ACTIVATE:
    if (s->selected == SHENG_PREVIEW_LANG_SLOT)
      s->lang ^= 1U;
    else
      s->acknowledged = s->selected;
    return 1;
  default:
    return 0;
  }
}

#endif
