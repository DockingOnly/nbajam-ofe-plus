// The match camera above 60 fps.
//
// The camera director (vtable method sub_8292C258) runs each coordinate of the camera's
// position and target, and its roll, through its own damped spring (sub_8292D078, one per
// axis, set up by sub_8292D440). The spring is a struct of floats: +0 damping, +4 stiffness,
// +8 dead zone, +12 top speed, +16 position, +20 velocity. Each call (one a frame) it eases a
// target that moved less than the dead zone in more gently, then steps the spring 10 times
// with a fixed step of 0.1: one unit of spring time a frame, tuned for 60 fps.
//
// So the spring's time went by frames, and at 240 fps the camera reacted four times as
// fast. The camera's target follows the ball in small steps; at 60 fps the spring eases into
// each over about half a second, so the steps blend into one smooth pan, but at 240 fps it
// settled on each within about a tenth of a second and the camera moved in pulses, about 9 a
// second, which players saw as the camera shaking from side to side as it panned across the
// court. Above 60 fps the step is now 0.1 x 60 / frame rate, so the spring covers the same
// time a second as at 60 fps (a smaller step only makes it more accurate). At 60 fps the game's
// own code runs.

#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_8292D078);  // camera: step one axis's spring toward f1

namespace {

float LoadF(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, sizeof(f));
  return f;
}

void StoreF(uint8_t* base, uint32_t address, float f) {
  uint32_t v;
  std::memcpy(&v, &f, sizeof(v));
  v = __builtin_bswap32(v);
  std::memcpy(base + address, &v, sizeof(v));
}

// Each step rounds to single precision as the game's code does.
float F(double x) { return static_cast<float>(x); }

}  // namespace

// The spring (r3) moves toward f1; returns its new position in f1.
extern "C" REX_FUNC(sub_8292D078) {
  const double period_ms = nbajam::FramePeriodMs();
  const double rate = period_ms > 0 ? 1000.0 / period_ms : 60.0;
  if (rate <= 60.5) {
    __imp__sub_8292D078(ctx, base);
    return;
  }
  const uint32_t s = ctx.r3.u32;
  const float damping = LoadF(base, s + 0);
  const float stiffness = LoadF(base, s + 4);
  const float dead_zone = LoadF(base, s + 8);
  const float top_speed = LoadF(base, s + 12);
  const float position = LoadF(base, s + 16);
  float velocity = LoadF(base, s + 20);
  float target = static_cast<float>(ctx.f1.f64);

  // Inside the dead zone the target is pulled toward the position (all of the way below 5%).
  if (dead_zone > 0.0f) {
    const float diff = F(double(target) - position);
    const float dist = std::fabs(diff);
    if (dist < dead_zone) {
      const float share = F(double(dist) / dead_zone);
      target = share > 0.05f ? F(std::fma(double(share), diff, position)) : position;
    }
  }

  const double step = F(0.1 * 60.0 / rate);
  float offset = F(double(position) - target);
  for (int i = 0; i < 10; ++i) {
    const float pull = F(double(stiffness) * offset);
    offset = F(std::fma(double(velocity), step, offset));
    const float accel = F(std::fma(double(damping), velocity, pull));
    float v = F(-std::fma(double(accel), step, -double(velocity)));
    if (v < -top_speed) v = -top_speed;
    if (v > top_speed) v = top_speed;
    velocity = v;
  }
  const float result = F(double(offset) + target);
  StoreF(base, s + 16, result);
  StoreF(base, s + 20, velocity);
  ctx.f1.f64 = result;
}
