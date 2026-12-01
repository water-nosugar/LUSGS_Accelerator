"""Pack a FASTSOLVER mode-3 snapshot and validate 5x5 block LU-SGS sweeps."""

from __future__ import annotations

import argparse
import ctypes
import ctypes.util
from dataclasses import dataclass
from decimal import Decimal, localcontext
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import sys
import tempfile

import numpy as np

from artifact_hash import file_sha256, stream_sha256
from single_line_dataset import N, solve_decimal


RAW_MAGIC = b"CFD5RAW1"
DATA_MAGIC = b"CFD5BSR1"
RAW_HEADER = struct.Struct("<8sIIIIQQ")
DATA_HEADER = struct.Struct("<8sIIIIQQQQQ32s")
INDEX = np.dtype("<u4")
SCALAR = np.dtype("<f8")
ORACLE_PRECISION = 80
PIVOT_EPSILON = 1e-12  # CFD_DEFAULT_PIVOT_EPSILON in step2_pivot.h


@dataclass
class Blocks:
    ptr: np.ndarray
    col: np.ndarray
    val: np.ndarray


@dataclass
class Snapshot:
    step: int
    a: Blocks
    rhs: np.ndarray


@dataclass
class Dataset:
    step: int
    perm: np.ndarray
    level_ptr: np.ndarray
    d: np.ndarray
    lower: Blocks
    upper: Blocks
    rhs: np.ndarray
    y: np.ndarray | None = None
    dq: np.ndarray | None = None


def read_array(stream, dtype, *shape):
    count = math.prod(shape)
    array = np.fromfile(stream, dtype=dtype, count=count)
    if array.size != count:
        raise ValueError("truncated array")
    return array.reshape(shape)


def read_header(stream, layout, expected_magic):
    header = stream.read(layout.size)
    if len(header) != layout.size:
        raise ValueError("truncated header")
    magic, version, size, step, reserved, *counts = layout.unpack(header)
    if (magic, version, size, reserved) != (expected_magic, 1, N, 0) or not step:
        raise ValueError("unsupported file format, block size, or snapshot step")
    return step, counts


def check_ptr(ptr, end):
    if ptr[0] != 0 or ptr[-1] != end or np.any(ptr[1:] < ptr[:-1]):
        raise ValueError("invalid row or level offsets")


def check_blocks(part, cells):
    check_ptr(part.ptr, len(part.col))
    if np.any(part.col >= cells) or not np.isfinite(part.val).all():
        raise ValueError("invalid column index or nonfinite matrix coefficient")


def read_snapshot(path):
    with path.open("rb") as stream:
        step, (n, z) = read_header(stream, RAW_HEADER, RAW_MAGIC)
        total = RAW_HEADER.size + 4 * (n + 1 + z) + 8 * (N * N * z + N * n)
        if not 0 < n <= z <= np.iinfo(INDEX).max or total != os.fstat(stream.fileno()).st_size:
            raise ValueError("invalid snapshot dimensions or file size")
        ptr = read_array(stream, INDEX, n + 1)
        col = read_array(stream, INDEX, z)
        val = read_array(stream, SCALAR, z, N, N)
        rhs = read_array(stream, SCALAR, n, N)
    a = Blocks(ptr, col, val)
    check_blocks(a, n)
    if not np.isfinite(rhs).all():
        raise ValueError("nonfinite snapshot RHS")
    return Snapshot(step, a, rhs)


def rows(ptr):
    return np.repeat(np.arange(len(ptr) - 1), np.diff(ptr))


def offsets(row, count):
    return np.concatenate(([0], np.cumsum(np.bincount(row, minlength=count))))


def diagonal_slots(row, col, n):
    slots = np.flatnonzero(row == col)
    if not np.array_equal(row[slots], np.arange(n)):
        raise ValueError("expected exactly one diagonal block per row")
    return slots


def make_schedule(snapshot):
    a = snapshot.a
    n = len(snapshot.rhs)
    row = rows(a.ptr)
    diagonal = diagonal_slots(row, a.col, n)
    below = row > a.col
    above = row < a.col

    # Orient the union of lower and upper dependencies by original cell number.
    # A single schedule then supports both sweeps, even for asymmetric patterns.
    child = np.concatenate((row[below], a.col[above]))
    parent = np.concatenate((a.col[below], row[above]))
    dependencies = parent[np.argsort(child, kind="stable")].tolist()
    bounds = offsets(child, n).tolist()
    level = [0] * n
    for i, (begin, end) in enumerate(zip(bounds[:-1], bounds[1:])):
        for j in range(begin, end):
            level[i] = max(level[i], level[dependencies[j]] + 1)

    perm = np.argsort(level, kind="stable")
    logical_id = np.empty(n, dtype=np.int64)
    logical_id[perm] = np.arange(n)
    logical_rows = logical_id[row]

    def split(mask, physical_row):
        slots = np.flatnonzero(mask)
        order = np.argsort(physical_row[slots], kind="stable")
        slots = slots[order]
        return Blocks(offsets(physical_row[slots], n), logical_id[a.col[slots]], a.val[slots])

    return Dataset(
        snapshot.step, perm, offsets(level, max(level) + 1), a.val[diagonal[perm]],
        split(below, logical_rows), split(above, n - 1 - logical_rows), snapshot.rhs[perm],
    )


def subtract_neighbors(rhs, part, physical_row, x):
    for slot in range(int(part.ptr[physical_row]), int(part.ptr[physical_row + 1])):
        neighbor = x[part.col[slot]]
        for component, coefficients in enumerate(part.val[slot].tolist()):
            rhs[component] -= sum(Decimal.from_float(a) * b for a, b in zip(coefficients, neighbor))


def reference_sweeps(dataset):
    """Use the single-line oracle's pivoted Decimal solve for each 5x5 block."""
    n = len(dataset.perm)
    with localcontext() as context:
        context.prec = ORACLE_PRECISION
        y = []
        for i in range(n):
            rhs = list(map(Decimal.from_float, dataset.rhs[i].tolist()))
            subtract_neighbors(rhs, dataset.lower, i, y)
            diagonal = list(map(Decimal.from_float, dataset.d[i].ravel().tolist()))
            y.append(solve_decimal(diagonal, rhs))

        dq = [None] * n
        for i in range(n - 1, -1, -1):
            physical = n - 1 - i
            if dataset.upper.ptr[physical] == dataset.upper.ptr[physical + 1]:
                dq[i] = y[i]
                continue
            rhs = [Decimal(0)] * N
            subtract_neighbors(rhs, dataset.upper, physical, dq)
            diagonal = list(map(Decimal.from_float, dataset.d[i].ravel().tolist()))
            correction = solve_decimal(diagonal, rhs)
            dq[i] = [value + delta for value, delta in zip(y[i], correction)]

    dataset.y = np.asarray(y, dtype=SCALAR)
    dataset.dq = np.asarray(dq, dtype=SCALAR)
    if not np.isfinite(dataset.y).all() or not np.isfinite(dataset.dq).all():
        raise ValueError("reference vector overflows binary64")


def min_unpivoted_pivots(diagonals, epsilon):
    """Replay the V36 SME rank-one updates with FP64 reciprocal and fused subtraction."""
    library = ctypes.CDLL(ctypes.util.find_library("m"))
    fma = library.fma
    fma.argtypes = [ctypes.c_double] * 3
    fma.restype = ctypes.c_double
    floor = max(epsilon, float.fromhex("0x1p-1024"))
    minimum = np.full(len(diagonals), np.nan)
    failures = []
    for i, matrix in enumerate(diagonals):
        lu = matrix.tolist()
        smallest = math.inf
        for k in range(N):
            pivot = lu[k][k]
            if not math.isfinite(pivot) or abs(pivot) <= floor:
                failures.append((i, k))
                break
            smallest = min(smallest, abs(pivot))
            reciprocal = 1.0 / pivot
            for col in range(k + 1, N):
                lu[k][col] *= reciprocal
            for row in range(k + 1, N):
                for col in range(k + 1, N):
                    lu[row][col] = fma(-lu[row][k], lu[k][col], lu[row][col])
        else:
            minimum[i] = smallest
    return minimum, failures


def distribution(values):
    finite = values[np.isfinite(values)]
    levels = [0, 1, 5, 50, 95, 99, 100]
    return {
        "nonfinite": len(values) - len(finite),
        "percentiles": dict(zip(map(str, levels), np.percentile(finite, levels).tolist()))
        if finite.size else {},
    }


def analyze(dataset, epsilon):
    n = len(dataset.perm)
    d = dataset.d
    condition = np.linalg.cond(d)
    edges = [1.0, 2.5, 3.0, 3.05, 3.07, 3.1, 3.25, 4.0, 8.0, math.inf]
    hist = np.histogram(condition[np.isfinite(condition)], bins=edges)[0]
    min_pivot, failures = min_unpivoted_pivots(d, epsilon)
    scaled = np.divide(min_pivot, np.max(np.abs(d), axis=(1, 2)))
    diag = np.abs(np.diagonal(d, axis1=1, axis2=2))
    dominant = (diag > np.abs(d).sum(axis=2) - diag).all(axis=1)
    return {
        "step": dataset.step,
        "cells": n,
        "nnz_blocks": n + len(dataset.lower.col) + len(dataset.upper.col),
        "strictly_row_diagonally_dominant_blocks": int(dominant.sum()),
        "condition_2": {
            **distribution(condition),
            "worst_original_cell": int(dataset.perm[np.argmax(condition)]),
            "histogram": [
                {"lo": lo, "hi": hi if math.isfinite(hi) else None, "blocks": int(count)}
                for lo, hi, count in zip(edges[:-1], edges[1:], hist)
            ],
        },
        "no_pivot_lu": {
            "epsilon": epsilon,
            "passed": n - len(failures),
            "failed": len(failures),
            "pass_fraction": (n - len(failures)) / n,
            "failures": [
                {"original_cell": int(dataset.perm[i]), "pivot_column": col}
                for i, col in failures
            ],
            "min_abs_pivot_per_passing_block": distribution(min_pivot[np.isfinite(min_pivot)]),
            "min_pivot_over_max_abs_coefficient": distribution(scaled[np.isfinite(scaled)]),
            "weakest_pivot_original_cell": (
                int(dataset.perm[np.nanargmin(min_pivot)]) if len(failures) < n else None
            ),
        },
        "levels": len(dataset.level_ptr) - 1,
        "level_width": distribution(np.diff(dataset.level_ptr)),
        **{
            side: {
                "blocks": len(part.col),
                "all_zero_blocks": int(np.count_nonzero(~np.any(part.val, axis=(1, 2)))),
                "max_blocks_per_row": int(np.diff(part.ptr).max()),
            }
            for side, part in (("lower", dataset.lower), ("upper", dataset.upper))
        },
        "oracle_decimal_digits": ORACLE_PRECISION,
    }


def dataset_sizes(n, levels, l, u):
    index_bytes = 4 * (n + levels + 1 + 2 * (n + 1) + l + u)
    padding = (-index_bytes) % 8
    payload = index_bytes + padding + 8 * (N * N * (n + l + u) + 3 * N * n)
    return padding, payload


def write_dataset(path, dataset):
    l, u = dataset.lower, dataset.upper
    dimensions = len(dataset.perm), len(dataset.level_ptr) - 1, len(l.col), len(u.col)
    padding, payload_bytes = dataset_sizes(*dimensions)
    arrays = (dataset.level_ptr, dataset.perm, l.ptr, l.col, u.ptr, u.col)
    values = (dataset.d, l.val, u.val, dataset.rhs, dataset.y, dataset.dq)
    parts = [
        *(memoryview(np.ascontiguousarray(a, dtype=INDEX)).cast("B") for a in arrays),
        bytes(padding),
        *(memoryview(np.ascontiguousarray(a, dtype=SCALAR).reshape(-1)).cast("B") for a in values),
    ]
    digest = hashlib.sha256()
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=f".{path.name}.", delete=False) as stream:
        temporary = Path(stream.name)
        try:
            stream.write(bytes(DATA_HEADER.size))
            for part in parts:
                stream.write(part)
                digest.update(part)
            if stream.tell() != DATA_HEADER.size + payload_bytes:
                raise ValueError("internal payload size mismatch")
            stream.seek(0)
            stream.write(DATA_HEADER.pack(DATA_MAGIC, 1, N, dataset.step, 0, *dimensions,
                                          payload_bytes, digest.digest()))
            stream.close()
            os.link(temporary, path)
        finally:
            temporary.unlink()
    return digest.hexdigest()


def read_dataset(path):
    with path.open("rb") as stream:
        step, (n, levels, l, u, length, digest) = read_header(stream, DATA_HEADER, DATA_MAGIC)
        padding, payload_bytes = dataset_sizes(n, levels, l, u)
        if (not 0 < levels <= n <= np.iinfo(INDEX).max or max(l, u) > np.iinfo(INDEX).max
                or length != payload_bytes or DATA_HEADER.size + length != os.fstat(stream.fileno()).st_size):
            raise ValueError("invalid dataset dimensions or file size")
        if stream_sha256(stream) != digest.hex():
            raise ValueError("payload SHA-256 mismatch")
        stream.seek(DATA_HEADER.size)
        level_ptr = read_array(stream, INDEX, levels + 1)
        perm = read_array(stream, INDEX, n)
        l_ptr = read_array(stream, INDEX, n + 1)
        l_col = read_array(stream, INDEX, l)
        u_ptr = read_array(stream, INDEX, n + 1)
        u_col = read_array(stream, INDEX, u)
        if stream.read(padding) != bytes(padding):
            raise ValueError("invalid alignment padding")
        d = read_array(stream, SCALAR, n, N, N)
        lower = Blocks(l_ptr, l_col, read_array(stream, SCALAR, l, N, N))
        upper = Blocks(u_ptr, u_col, read_array(stream, SCALAR, u, N, N))
        rhs, y, dq = (read_array(stream, SCALAR, n, N) for _ in range(3))

    check_ptr(level_ptr, n)
    if np.any(level_ptr[1:] == level_ptr[:-1]) or not np.array_equal(np.sort(perm), np.arange(n)):
        raise ValueError("invalid level partition or cell permutation")
    logical_level = rows(level_ptr)
    check_blocks(lower, n)
    check_blocks(upper, n)
    if (np.any(logical_level[lower.col] >= logical_level[rows(lower.ptr)])
            or np.any(logical_level[upper.col] <= logical_level[n - 1 - rows(upper.ptr)])):
        raise ValueError("an edge violates the sweep schedule")
    if not all(np.isfinite(v).all() for v in (d, rhs, y, dq)):
        raise ValueError("nonfinite diagonal, RHS, or reference value")
    return Dataset(step, perm, level_ptr, d, lower, upper, rhs, y, dq)


def compare_snapshot(dataset, snapshot):
    n = len(dataset.perm)
    if dataset.step != snapshot.step or n != len(snapshot.rhs):
        raise ValueError("snapshot and dataset describe different steps or meshes")
    a = snapshot.a
    row = rows(a.ptr)
    diagonal = diagonal_slots(row, a.col, n)

    def same_bits(actual, expected):
        return np.array_equal(actual.view("<u8"), expected.view("<u8"))

    if (not same_bits(dataset.d, a.val[diagonal[dataset.perm]])
            or not same_bits(dataset.rhs, snapshot.rhs[dataset.perm])):
        raise ValueError("diagonal or RHS changed during packing")
    for part, mask, reverse in (
        (dataset.lower, row > a.col, False), (dataset.upper, row < a.col, True)
    ):
        physical = rows(part.ptr)
        original_row = dataset.perm[n - 1 - physical if reverse else physical]
        original_col = dataset.perm[part.col]
        order = np.argsort(original_row, kind="stable")
        if (not np.array_equal(original_row[order], row[mask])
                or not np.array_equal(original_col[order], a.col[mask])
                or not same_bits(part.val[order], a.val[mask])):
            raise ValueError("off-diagonal structure, order, or values changed during packing")


def offdiag_matvec(part, x, first, last):
    begin, end = part.ptr[first], part.ptr[last]
    products = np.einsum("ijk,ik->ij", part.val[begin:end], x[part.col[begin:end]])
    result = np.zeros((last - first, N))
    np.add.at(result, rows(part.ptr[first:last + 1]), products)
    return result


def verify_sweeps(dataset):
    n = len(dataset.perm)
    d, lower, upper = dataset.d, dataset.lower, dataset.upper
    y, dq = dataset.y, dataset.dq
    dy = (d @ y[..., None])[..., 0]

    def relative_norm(delta, scale):
        return float(np.linalg.norm(delta) / max(np.linalg.norm(scale), np.finfo(SCALAR).tiny))

    fwd = dy + offdiag_matvec(lower, y, 0, n)
    bwd = (d @ (dq - y)[..., None])[..., 0] + offdiag_matvec(upper, dq, 0, n)[::-1]
    ax = ((d @ dq[..., None])[..., 0] + offdiag_matvec(lower, dq, 0, n)
          + offdiag_matvec(upper, dq, 0, n)[::-1])

    # Independent FP64 pivoted replay using NumPy/LAPACK and the stored levels.
    level_ptr = dataset.level_ptr.tolist()
    levels = list(zip(level_ptr[:-1], level_ptr[1:]))
    check_y = np.zeros_like(y)
    check_dq = np.zeros_like(dq)
    for first, last in levels:
        b = dataset.rhs[first:last] - offdiag_matvec(lower, check_y, first, last)
        check_y[first:last] = np.linalg.solve(d[first:last], b[..., None])[..., 0]
    check_dy = (d @ check_y[..., None])[..., 0]
    for first, last in reversed(levels):
        b = check_dy[first:last] - offdiag_matvec(upper, check_dq, n - last, n - first)[::-1]
        check_dq[first:last] = np.linalg.solve(d[first:last], b[..., None])[..., 0]

    errors = {
        "forward_relative_l2_residual": relative_norm(fwd - dataset.rhs, dataset.rhs),
        "backward_relative_l2_residual": relative_norm(bwd, dy),
        "lapack_y_relative_l2_error": relative_norm(check_y - y, y),
        "lapack_dq_relative_l2_error": relative_norm(check_dq - dq, dq),
    }
    if any(not math.isfinite(error) or error > 1e-12 for error in errors.values()):
        raise ValueError(f"oracle verification failed: {errors}")
    return {
        **errors,
        "lapack_y_max_abs_error": float(np.max(np.abs(check_y - y))),
        "lapack_dq_max_abs_error": float(np.max(np.abs(check_dq - dq))),
        "full_A_relative_l2_residual_after_one_sweep": relative_norm(ax - dataset.rhs, dataset.rhs),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build")
    build.add_argument("snapshot", type=Path)
    build.add_argument("dataset", type=Path)
    build.add_argument("--pivot-epsilon", type=float, default=PIVOT_EPSILON)
    verify = sub.add_parser("verify")
    verify.add_argument("dataset", type=Path)
    verify.add_argument("--snapshot", type=Path)
    args = parser.parse_args()
    if args.command == "build":
        if not math.isfinite(args.pivot_epsilon) or args.pivot_epsilon < 0:
            parser.error("--pivot-epsilon must be finite and nonnegative")
        if args.dataset.exists():
            parser.error(f"dataset already exists: {args.dataset}")
        dataset = make_schedule(read_snapshot(args.snapshot))
        report = analyze(dataset, args.pivot_epsilon)
        print("Computed diagonal diagnostics. Computing Decimal reference sweeps.", file=sys.stderr)
        reference_sweeps(dataset)
        report["payload_sha256"] = write_dataset(args.dataset, dataset)
        report["snapshot_sha256"] = file_sha256(args.snapshot)
    else:
        dataset = read_dataset(args.dataset)
        report = verify_sweeps(dataset)
        if args.snapshot:
            compare_snapshot(dataset, read_snapshot(args.snapshot))
            report["snapshot_bitwise_match"] = True
            report["snapshot_sha256"] = file_sha256(args.snapshot)
    report["dataset_sha256"] = file_sha256(args.dataset)
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
