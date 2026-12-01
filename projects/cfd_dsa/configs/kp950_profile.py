"""Single-core Kunpeng 950 evaluation assumptions, pending machine calibration."""

CPU_CLOCK_MHZ = 2500
SVE_QUADS = 4
SME_QUADS = 4
CACHES = dict(l1i='128KiB', l1d='64KiB', l2='1MiB')
CACHE_TIMING = dict(
    l1i=dict(tag_latency=1, data_latency=1, response_latency=2),
    l1d=dict(tag_latency=1, data_latency=1, response_latency=2),
    l2=dict(tag_latency=4, data_latency=4, response_latency=4),
    l3=dict(tag_latency=12, data_latency=12, response_latency=12),
)
DDR5_CHANNELS = 2
VECTOR_CACHE = dict(size=65536, tag_latency=2, data_latency=2,
                    response_latency=2, mshrs=128, write_buffers=64)
TIMINGS = {
    'kp950-nom': dict(fma=5, mul=4, add=4, div=12, div_ii=4, mova=3),
    'kp950-cons': dict(fma=6, mul=5, add=5, div=16, div_ii=4, mova=4),
}


def controller_ticks(mhz):
    if not 1 <= mhz <= 10000:
        raise ValueError('KP950 clock must be in MHz and fit the grid timing interface')
    return (1_000_000 + mhz//2) // mhz


def cpu_fp_latencies(timing):
    """FP64 class latencies for the architectural software comparison."""
    return {
        'MatrixOP': timing['fma'],
        'FloatMultAcc': timing['fma'], 'SimdFloatMultAcc': timing['fma'],
        'FloatMult': timing['mul'], 'SimdFloatMult': timing['mul'],
        'FloatAdd': timing['add'], 'SimdFloatAdd': timing['add'],
        'FloatDiv': timing['div'], 'SimdFloatDiv': timing['div'],
    }
