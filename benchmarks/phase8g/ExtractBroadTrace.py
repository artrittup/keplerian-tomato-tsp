"""Extract selected initial broad passes from the verified default ESA easy trace."""

import argparse
import hashlib
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    record_size = 24
    header = b"KTTSPQ1\n"
    matrix_calls = 1_204_224
    schedule_calls = 3_999_952
    validation_calls = 144
    expected_size = len(header) + record_size * (matrix_calls + schedule_calls + validation_calls)
    legs = 48
    bands = 32
    selected_legs = {0, 6, 13, 20, 27, 34, 41, 47}
    expected_hash = "11a9acc916fbd29f51dbdec6fd68f6e9cc99b84edeede704223b789d90afb8a4"

    with args.trace.open("rb") as trace:
        if args.trace.stat().st_size != expected_size or trace.read(len(header)) != header:
            parser.error("expected the logical trace of the default ESA easy baseline")
        trace.seek(0)
        digest = hashlib.sha256()
        for chunk in iter(lambda: trace.read(1024 * 1024), b""):
            digest.update(chunk)
        if digest.hexdigest() != expected_hash:
            parser.error("trace differs from the verified default ESA easy query sequence")
        trace.seek(len(header) + matrix_calls * record_size)
        with args.output.open("xb") as output:
            output.write(header)
            samples = 0
            calls_per_leg, extra_legs = divmod(schedule_calls, legs)
            for leg in range(legs):
                calls_per_band, extra_bands = divmod(calls_per_leg + (leg < extra_legs), bands)
                for band in range(bands):
                    allowance = calls_per_band + (band < extra_bands)
                    # The measured default run spent each band's full quota and 50% on refinement.
                    broad = allowance - allowance * 50 // 100
                    if leg in selected_legs:
                        output.write(trace.read(broad * record_size))
                        samples += broad
                        allowance -= broad
                    trace.seek(allowance * record_size, 1)
    print(f"Extracted {samples} original queries")


if __name__ == "__main__":
    main()
