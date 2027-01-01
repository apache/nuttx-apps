/****************************************************************************
 * apps/games/sega_genesis/src/genesis_pace.h
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/**
 * @file genesis_pace.h
 * @brief Schedule 30 Hz presentations without accumulating rounding error.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PACE_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PACE_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct genesis_pace
{
  uint64_t deadline;
  unsigned fraction; /* Thirds of a microsecond. */
  unsigned guest_hz;
  unsigned rate;
  unsigned phase;
  unsigned samples;
  unsigned misses;
  unsigned spare;
  unsigned good_windows;
};

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/**
 * @brief Add one 30 Hz period, carrying the fractional microsecond every
 *     third frame.
 */

static inline void
genesis_advance(struct genesis_pace *p)
{
  p->deadline += 33333;
  if (++p->fraction == 3)
    {
      p->fraction = 0;
      p->deadline++;
    }
}

/**
 * @brief Decide whether this guest frame is due for presentation.
 */

static inline int
genesis_draw(int play, uint32_t frame, unsigned divider)
{
  return play ? !(frame & 1u) : frame % divider == 0;
}

/** @brief Start with frame zero eligible for the first display slot. */

static inline void
genesis_schedule(struct genesis_pace *p, unsigned guest_hz, unsigned rate)
{
  *p = (struct genesis_pace)
    {
      .guest_hz = guest_hz,
      .rate = rate,
      .phase = guest_hz - rate
    };
}

/**
 * @brief Advance only presentation timing. Guest ticks are never discarded.
 */

static inline int
genesis_due(struct genesis_pace *p)
{
  p->phase += p->rate;
  if (p->phase < p->guest_hz)
    return 0;
  p->phase -= p->guest_hz;
  if (p->rate == 25)
    {
      p->deadline += 40000;
    }
  else if (p->rate == 20)
    p->deadline += 50000;
  else
    {
      genesis_advance(p);
      if (p->rate == 15)
        genesis_advance(p);
    }
  return 1;
}

/**
 * @brief Reduce output under sustained pressure and recover conservatively.
 * @param ready Time before the presentation wait, in monotonic microseconds.
 * @param floor Minimum output target (15, 20 or 30).
 *
 * Ten presentations include full PAL cadence patterns. Ignore small timer
 * jitter and require three comfortable windows before increasing load.
 */

static inline void
genesis_feedback(struct genesis_pace *p, uint64_t ready, unsigned floor)
{
  if (ready > p->deadline + 1500)
    p->misses++;
  if (ready < p->deadline)
    {
      uint64_t slack = p->deadline - ready;
      p->spare += slack > 66667 ? 66667 : (unsigned)slack;
    }
  if (++p->samples < 10)
    return;

  if (p->misses >= 6 && p->rate > floor)
    {
      /* PAL can show every other guest frame instead of dropping
       * straight to an uneven two/three-frame cadence at 20 Hz.
       */

      if (p->guest_hz == 50 && p->rate == 30)
        {
          p->rate = 25;
        }
      else
        {
          p->rate = p->rate > 20 ? 20 : 15;
        }
      p->good_windows = 0;
    }
  else if (p->rate < 30 && p->misses <= 1 && p->spare >= 80000)
    {
      if (++p->good_windows == 3)
        {
          if (p->guest_hz == 50 && p->rate == 20)
            {
              p->rate = 25;
            }
          else
            {
              p->rate = p->rate == 15 ? 20 : 30;
            }
          p->good_windows = 0;
        }
    }
  else
    p->good_windows = 0;
  p->samples = 0;
  p->misses = 0;
  p->spare = 0;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PACE_H */
