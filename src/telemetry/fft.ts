export interface SpectrumResult {
  frequencies: number[];
  amplitudes: number[];
  resolution: number;
  peakFrequency: number | null;
  sampleCount: number;
  window: "hann";
}

/**
 * One complete, uniformly sampled acquisition only. Invalid / partial frames
 * return null; this function deliberately never pads, trims, or joins frames.
 * Amplitudes are single-sided peak values in the input signal's own unit.
 */
export function computeSpectrum(
  samples: readonly number[],
  sampleRate: number,
): SpectrumResult | null {
  const n = samples.length;
  if (
    n < 8 ||
    !Number.isInteger(Math.log2(n)) ||
    !Number.isFinite(sampleRate) ||
    sampleRate <= 0 ||
    !samples.every(Number.isFinite)
  )
    return null;

  // Incremental mean avoids overflowing the sum for large finite inputs.
  const mean = samples.reduce(
    (value, sample, index) => value + (sample - value) / (index + 1),
    0,
  );
  if (!Number.isFinite(mean)) return null;
  const real = new Float64Array(n);
  const imaginary = new Float64Array(n);
  let windowSum = 0;
  for (let i = 0; i < n; i++) {
    const window = 0.5 * (1 - Math.cos((2 * Math.PI * i) / (n - 1)));
    real[i] = (samples[i]! - mean) * window;
    windowSum += window;
  }

  // Iterative radix-2 Cooley–Tukey FFT, in-place bit reversal.
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n / 2;
    while (j >= bit) {
      j -= bit;
      bit /= 2;
    }
    j += bit;
    if (i < j) [real[i], real[j]] = [real[j]!, real[i]!];
  }
  for (let size = 2; size <= n; size *= 2) {
    const angle = (-2 * Math.PI) / size;
    const stepReal = Math.cos(angle);
    const stepImaginary = Math.sin(angle);
    for (let start = 0; start < n; start += size) {
      let twiddleReal = 1;
      let twiddleImaginary = 0;
      for (let offset = 0; offset < size / 2; offset++) {
        const even = start + offset;
        const odd = even + size / 2;
        const oddReal =
          real[odd]! * twiddleReal - imaginary[odd]! * twiddleImaginary;
        const oddImaginary =
          real[odd]! * twiddleImaginary + imaginary[odd]! * twiddleReal;
        real[odd] = real[even]! - oddReal;
        imaginary[odd] = imaginary[even]! - oddImaginary;
        real[even] += oddReal;
        imaginary[even] += oddImaginary;
        const nextReal =
          twiddleReal * stepReal - twiddleImaginary * stepImaginary;
        twiddleImaginary =
          twiddleReal * stepImaginary + twiddleImaginary * stepReal;
        twiddleReal = nextReal;
      }
    }
  }

  const resolution = sampleRate / n;
  const frequencies: number[] = [];
  const amplitudes: number[] = [];
  const magnitudes: number[] = [];
  let peakBin: number | null = null;
  let peakAmplitude = 0;
  for (let bin = 0; bin <= n / 2; bin++) {
    const scale = bin === 0 || bin === n / 2 ? 1 : 2;
    const magnitude = Math.hypot(real[bin]!, imaginary[bin]!);
    const amplitude = (magnitude / windowSum) * scale;
    if (!Number.isFinite(amplitude)) return null;
    frequencies.push(bin * resolution);
    amplitudes.push(amplitude);
    magnitudes.push(magnitude);
  }
  // Locate actual local peaks before single-sided scaling, then compare their
  // corrected amplitudes. This prevents a Hann neighbour beside Nyquist from
  // being mistaken for its tone, while preserving peak-amplitude comparisons.
  // DC is excluded because the input mean was removed.
  for (let bin = 1; bin <= n / 2; bin++) {
    if (
      magnitudes[bin]! >= magnitudes[bin - 1]! &&
      (bin === n / 2 || magnitudes[bin]! >= magnitudes[bin + 1]!) &&
      amplitudes[bin]! > peakAmplitude
    ) {
      peakAmplitude = amplitudes[bin]!;
      peakBin = bin;
    }
  }
  return {
    frequencies,
    amplitudes,
    resolution,
    peakFrequency: peakBin === null ? null : peakBin * resolution,
    sampleCount: n,
    window: "hann",
  };
}
