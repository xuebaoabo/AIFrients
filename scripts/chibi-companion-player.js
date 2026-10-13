/* Shared, deterministic companion schedule and fixed-plate preview compositor. */
const ChibiCompanion = (() => {
  function action(clip, elapsed) {
    const time = Math.max(0, Math.min(clip.cycle_ms - 1, Math.floor(elapsed)));
    let remaining = time, frame = 0;
    for (; frame < clip.frames.length - 1; frame++) {
      if (remaining < clip.frames[frame].duration_ms) break;
      remaining -= clip.frames[frame].duration_ms;
    }
    return {frame, opacity: Math.max(0, Math.min(1, time / 180, (clip.cycle_ms - time) / 180)), eyesOnly: false, phase: '小动作'};
  }
  function sample(clip, elapsed) {
    const profile = clip.profile;
    const period = profile.delays.reduce((sum, value) => sum + value, 0) + 4 * clip.cycle_ms;
    let local = Math.max(0, Math.floor(elapsed)) % period;
    for (const quiet of profile.delays) {
      if (local < quiet) {
        if (profile.blink.length) {
          const blinkClock = local % 27000;
          for (const onset of [5200, 12900, 21900]) {
            const t = blinkClock - onset;
            if (t < 0 || t >= 220) continue;
            if (t < 55) return {frame: profile.blink[0], opacity: t / 55, eyesOnly: true, phase: '眨眼'};
            if (t < 155) return {frame: profile.blink[1], opacity: 1, eyesOnly: true, phase: '眨眼'};
            return {frame: profile.blink[2], opacity: (220 - t) / 65, eyesOnly: true, phase: '眨眼'};
          }
        }
        return {frame: 0, opacity: 0, eyesOnly: false, phase: '安静陪伴'};
      }
      local -= quiet;
      if (local < clip.cycle_ms) return action(clip, local);
      local -= clip.cycle_ms;
    }
    return {frame: 0, opacity: 0, eyesOnly: false, phase: '安静陪伴'};
  }
  function draw(ctx, clip, sample, images) {
    ctx.clearRect(0, 0, 1122, 1402);
    ctx.imageSmoothingEnabled = false;
    ctx.globalCompositeOperation = 'source-over'; ctx.globalAlpha = 1;
    const base = clip.frames[0];
    const baseImage = images[base.atlas_index];
    ctx.drawImage(baseImage, ...base.source_rect, ...base.destination_rect);
    if (!sample.frame || sample.opacity <= 0) return;
    const frame = clip.frames[sample.frame], image = images[frame.atlas_index];
    const [scale, tx, ty] = clip.registrations[sample.frame];
    const [x, y, w, h] = frame.destination_rect;
    const destination = [x * scale + tx, y * scale + ty, w * scale, h * scale];
    const patch = (rect, weight) => {
      ctx.save(); ctx.beginPath(); ctx.rect(...rect); ctx.clip();
      ctx.globalCompositeOperation = 'copy'; ctx.globalAlpha = 1 - sample.opacity * weight;
      ctx.drawImage(baseImage, ...base.source_rect, ...base.destination_rect);
      ctx.globalCompositeOperation = 'lighter'; ctx.globalAlpha = sample.opacity * weight;
      ctx.drawImage(image, ...frame.source_rect, ...destination); ctx.restore();
    };
    const count = sample.eyesOnly ? 2 : clip.profile.regions.length;
    for (let step = 0; step < count; step++) {
      const index = sample.eyesOnly ? step : (step + 2) % count;
      if (clip.id === 'dance' && index < 2) continue;
      const region = clip.profile.regions[index];
      let [left, top, width, height] = [region[0] * 1122, 244 + region[1] * 1122, region[2] * 1122, region[3] * 1122];
      const feather = Math.min(12, width * .18, height * .18) / 3;
      for (let band = 0; band < 3; band++) {
        const weight = (band + 1) / 4;
        patch([left, top, width, feather], weight);
        patch([left, top + height - feather, width, feather], weight);
        patch([left, top + feather, feather, height - 2 * feather], weight);
        patch([left + width - feather, top + feather, feather, height - 2 * feather], weight);
        left += feather; top += feather; width -= 2 * feather; height -= 2 * feather;
      }
      patch([left, top, width, height], 1);
    }
    ctx.globalCompositeOperation = 'source-over'; ctx.globalAlpha = 1;
  }
  return {sample, action, draw};
})();
if (typeof module !== 'undefined' && module.exports) module.exports = ChibiCompanion;
