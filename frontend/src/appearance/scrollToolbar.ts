/** Direction thresholds prevent touchpad jitter and top-edge bounce from folding chrome. */
export function createToolbarScrollState() {
  let previousTop = 0;
  let direction = 0;
  let travelled = 0;
  let compact = false;

  return {
    update(scrollTop: number): boolean {
      const top = Math.max(0, scrollTop);
      const delta = top - previousTop;
      previousTop = top;
      if (top <= 32) {
        compact = false;
        direction = travelled = 0;
        return compact;
      }
      if (Math.abs(delta) < 1) return compact;
      const nextDirection = Math.sign(delta);
      if (nextDirection !== direction) travelled = 0;
      direction = nextDirection;
      travelled += Math.abs(delta);
      if (direction > 0 && top >= 96 && travelled >= 24) compact = true;
      if (direction < 0 && travelled >= 16) compact = false;
      return compact;
    },
    reset(scrollTop = 0) {
      previousTop = Math.max(0, scrollTop);
      direction = travelled = 0;
      compact = false;
    },
  };
}
