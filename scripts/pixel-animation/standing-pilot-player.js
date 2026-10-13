(function (root) {
  'use strict';
  const blinkDuration = 356;
  const firstEvents = [2800, 7600, 13100, 18900, 19750, 26700, 34400];
  function blinkPhase(ms) {
    if (ms < 0 || ms >= blinkDuration) return 0;
    if (ms < 110) return 1 + Math.floor(ms / 10);
    if (ms < 180) return 12;
    return 11 - Math.floor((ms - 180) / 16);
  }
  function createSchedule() {
    const events = [...firstEvents];
    let seed = 0x584d2026;
    function random() {
      seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
      return seed / 4294967296;
    }
    function extend(ms) {
      while (events[events.length - 1] < ms + 12000) {
        const next = events[events.length - 1] + 4300 + Math.floor(random() * 4000);
        events.push(next);
        if (random() < 0.13) events.push(next + 620 + Math.floor(random() * 250));
      }
    }
    function phaseAt(ms) {
      ms = Math.max(0, ms);
      extend(ms);
      let lo = 0, hi = events.length;
      while (lo < hi) {
        const mid = (lo + hi) >>> 1;
        if (events[mid] <= ms) lo = mid + 1; else hi = mid;
      }
      return lo === 0 ? 0 : blinkPhase(ms - events[lo - 1]);
    }
    return { phaseAt, eventStarts(ms) { extend(ms); return events.filter(t => t <= ms); } };
  }
  function draw(context, body, eyes, spec, phase) {
    context.imageSmoothingEnabled = false;
    context.clearRect(0, 0, spec.canvas.width, spec.canvas.height);
    context.drawImage(body, 0, 0);
    for (const eye of spec.eyes) {
      context.drawImage(eyes, phase * 280 + eye.atlasOffsetX, 0, eye.w, eye.h,
        eye.x, eye.y, eye.w, eye.h);
    }
  }
  const api = { blinkDuration, blinkPhase, createSchedule, draw };
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.StandingPilot = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
