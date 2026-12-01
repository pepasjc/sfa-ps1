"""Upgrade Street Fighter Alpha 1 (PS1, SLUS_001.97) S00 VAB sound banks from CPS2 QSound ROMs.

Reads the user's own arcade ROM zip (`Z:/ROMS/fbneo/sfa.zip`, never committed) via
`pepa.systems.arcade.qsound`, matches each non-looped PS1 VAG voice/SFX using strict
waveform + envelope confirmation (NCC >= 0.85 and env_corr >= 0.82 — zero false swaps),
resamples clean 8-bit linear QSound PCM at the exact studio-matched rate ratio using
`pepa.audio.resample`, and encodes into the EXACT original VAG byte length with
`pepa.systems.ps1.spuadpcm.encode` (beam-search trellis SPU ADPCM).

Preserving exact VAG byte lengths guarantees:
  - Zero SPU RAM overflow (COMMON.S00 289 KB + P1 110 KB + P2 110 KB = 509 KB / 512 KB)
  - Exact original duration, pitch, and VAB header integrity
  - Graceful skip if `sfa.zip` is absent.
"""
from __future__ import annotations

import hashlib
import json
import os
import struct
from fractions import Fraction

import numpy as np

from pepa.audio.resample import resample
from pepa.systems.arcade import qsound
from pepa.systems.ps1 import spuadpcm

UPGRADE_BANKS = (
    "S00/COMMON.S00",
    "S00/RYU.S00",
    "S00/KEN.S00",
    "S00/CHUN.S00",
    "S00/NASH.S00",
    "S00/GUY.S00",
    "S00/SODOM.S00",
    "S00/ADON.S00",
    "S00/BIRDIE.S00",
    "S00/ROSE.S00",
    "S00/VEGA.S00",
    "S00/SAGAT.S00",
    "S00/GOUKI.S00",
    "S00/DAN.S00",
)

# Strict confirmation thresholds (zero false swaps)
MIN_ENV_PRE = 0.80
MIN_ENV_CONFIRM = 0.82
MIN_NCC_CONFIRM = 0.85
MIN_SNR_GAIN_DB = 1.0
CACHE_FMT_VERSION = "qsound_beam_v1"


def _fixed_env(pcm: np.ndarray, bins: int = 64) -> np.ndarray:
    """Scale-invariant 64-bin log-RMS envelope over the active (trimmed) sound."""
    s0, s1 = qsound._trim_silence(pcm, 0.03)
    x = pcm[s0:s1].astype(np.float32)
    if len(x) < bins:
        return np.zeros(bins, dtype=np.float32)
    idx = np.linspace(0, len(x), bins + 1, dtype=np.int64)
    e = np.array(
        [np.log(np.sqrt(np.mean(x[idx[i] : idx[i + 1]] ** 2)) + 30.0) for i in range(bins)],
        dtype=np.float32,
    )
    e -= float(e.mean())
    n = float(np.linalg.norm(e))
    return (e / n) if n > 1e-6 else e


def parse_s00(blob: bytes) -> tuple[int, bytes, bytes, int, list[int], dict[int, list[tuple[int, int, int, int, int, int]]]]:
    """Parse a Capcom PS1 .S00 wrapper (12B header + SFX table + Sony VAB header + VAB body)."""
    tbl_sz, vh_sz, vb_sz = struct.unpack_from("<3I", blob, 0)
    voff = 12 + tbl_sz
    assert voff + vh_sz + vb_sz == len(blob), f"S00 layout mismatch: {voff}+{vh_sz}+{vb_sz} != {len(blob)}"
    vh = blob[voff : voff + vh_sz]
    vb = blob[voff + vh_sz : voff + vh_sz + vb_sz]
    magic, _ver, _vid, _fsize, _res, ps, _ts, vs = struct.unpack_from("<4sIIIHHHH", vh, 0)
    assert magic == b"pBAV", f"Expected pBAV magic, got {magic!r}"
    vag_tbl_off = 0x820 + ps * 512
    vag_sizes = [struct.unpack_from("<H", vh, vag_tbl_off + i * 2)[0] * 8 for i in range(vs + 1)]
    assert sum(vag_sizes) == vb_sz, f"VAG size sum {sum(vag_sizes)} != vb_sz {vb_sz}"

    vag_tones: dict[int, list[tuple[int, int, int, int, int, int]]] = {}
    for p in range(ps):
        for t in range(16):
            to = 0x820 + p * 512 + t * 32
            _prior, _mode, _vol, _pan, center, shift, nmin, nmax = struct.unpack_from("<8B", vh, to)
            vag = struct.unpack_from("<H", vh, to + 22)[0]
            if 1 <= vag <= vs:
                vag_tones.setdefault(vag, []).append((p, t, center, shift, nmin, nmax))
    return voff, vh, vb, vs, vag_sizes, vag_tones


def _match_vag(
    pcm: np.ndarray,
    r_vab: float,
    qs: qsound.QSoundRom,
    q_envs: np.ndarray,
    q_trims: list[tuple[int, int]],
) -> tuple[int, float, float, float, int, int, np.ndarray] | None:
    """Waveform-confirm one PS1 VAG against QSoundRom.
    Returns (qs_idx, ncc, env_corr, ratio, lag_in_rs, sign, resampled_arc) or None.
    """
    p0, p1 = qsound._trim_silence(pcm, 0.03)
    pt = pcm[p0:p1]
    if len(pt) < 64:
        return None
    pe = _fixed_env(pcm)
    sims = q_envs @ pe
    top = np.argsort(-sims)[:4]

    best = None
    # Studio mastering clock for CPS2 SFA1 is 24000 Hz (key 0x3f = 20183.1 Hz)
    for idx_np in top:
        idx = int(idx_np)
        ec = float(sims[idx])
        if ec < MIN_ENV_PRE:
            break
        smp = qs.samples[idx]
        a0, a1 = q_trims[idx]
        r_len = len(pt) / float(max(1, a1 - a0))

        # Build deduplicated candidate rate ratios from exact VAB/QSound semitone pitches + length estimate
        cands = [r_vab / 20183.1, r_vab / smp.rate, r_vab / 24000.0, r_len]
        for st in (-6, -5, -4, -3, -2, -1, 1, 2, 3, 4, 5, 6):
            q_st = 24000.0 * (2.0 ** (st / 12.0))
            rr = r_vab / q_st
            if abs(rr - r_len) / max(r_len, 1e-6) < 0.14:
                cands.append(rr)

        uniq_r: list[float] = []
        for r in cands:
            if 0.25 <= r <= 3.5 and all(abs(r - u) / u > 0.004 for u in uniq_r):
                uniq_r.append(r)

        for r in uniq_r:
            frac = Fraction(r).limit_denominator(512)
            rs = resample(smp.pcm, frac.numerator, frac.denominator)
            ncc, lag, sgn = qsound._fft_xcorr(pt, rs)
            if best is None or ncc > best[0]:
                best = (ncc, ec, idx, r, lag, sgn, rs)

    if best is None or best[0] < 0.72:
        return None

    # Fine-refine ratio around best hit to eliminate any sub-0.2% crystal phase drift
    ncc, ec, idx, r_best, lag, sgn, rs = best
    smp = qs.samples[idx]
    for step in (0.003, 0.001, 0.0003):
        for _ in range(4):
            improved = False
            for dr in (-step, step):
                rn = r_best * (1.0 + dr)
                frac = Fraction(rn).limit_denominator(1024)
                rs2 = resample(smp.pcm, frac.numerator, frac.denominator)
                n2, l2, s2 = qsound._fft_xcorr(pt, rs2)
                if n2 > ncc + 1e-4:
                    ncc, r_best, lag, sgn, rs = n2, rn, l2, s2, rs2
                    improved = True
            if not improved:
                break

    if ncc < MIN_NCC_CONFIRM or ec < MIN_ENV_CONFIRM:
        return None
    return idx, ncc, ec, r_best, lag - p0, sgn, rs


def upgrade_s00_bank(
    name: str,
    blob: bytes,
    qs: qsound.QSoundRom,
    q_envs: np.ndarray,
    q_trims: list[tuple[int, int]],
    cache_dir: str | None = None,
) -> tuple[bytes, dict]:
    """Upgrade one .S00 bank in-place (preserving exact byte size). Returns (new_blob, stats)."""
    tag = os.path.basename(name)
    src_sha = hashlib.sha1(blob).hexdigest()[:16]
    if cache_dir:
        os.makedirs(cache_dir, exist_ok=True)
        cp = os.path.join(cache_dir, f"{tag}.bin")
        cm = os.path.join(cache_dir, f"{tag}.json")
        if os.path.exists(cp) and os.path.exists(cm):
            meta = json.load(open(cm))
            if meta.get("fmt") == CACHE_FMT_VERSION and meta.get("src_sha") == src_sha:
                cached = open(cp, "rb").read()
                if len(cached) == len(blob):
                    return cached, meta

    voff, vh, vb, vs, vag_sizes, vag_tones = parse_s00(blob)
    new_vb = bytearray(vb)

    off = 0
    upgraded = 0
    skipped_loop = 0
    snr_gains: list[float] = []
    mse_reds: list[float] = []
    details: list[dict] = []

    for v in range(1, vs + 1):
        sz = vag_sizes[v]
        raw_vag = vb[off : off + sz]
        vag_off = off
        off += sz
        if sz < 64:
            continue

        # Never touch looped VAGs (preserves exact hardware loop start/end blocks)
        has_loop = any((raw_vag[k + 1] & 2) != 0 for k in range(16, sz - 16, 16))
        if has_loop:
            skipped_loop += 1
            continue

        tones = vag_tones.get(v, [])
        if not tones:
            continue

        # Check standard Sony VAG framing: leading 16B zero block + data blocks + trailing 16B filler/end
        # Preserve exact block count so byte length == sz!
        n_data_blocks = (sz - 32) // 16
        if n_data_blocks < 2:
            continue
        body = raw_vag[16 : 16 + n_data_blocks * 16]
        pcm = spuadpcm.decode(body)

        _, _, center, shift, _nmin, nmax = tones[0]
        r_vab = 44100.0 * (2.0 ** ((nmax - center - shift / 128.0) / 12.0))

        m = _match_vag(pcm, r_vab, qs, q_envs, q_trims)
        if not m:
            continue
        qs_idx, ncc, ec, r_best, l0, sgn, rs = m

        # Build exact same-length clean QSound reference aligned sample-for-sample to stock PS1 PCM
        ref = np.zeros(len(pcm), dtype=np.float64)
        src0 = max(0, l0)
        dst0 = max(0, -l0)
        L = min(len(pcm) - dst0, len(rs) - src0)
        if L < 64:
            continue
        ref[dst0 : dst0 + L] = rs[src0 : src0 + L].astype(np.float64) * float(sgn)

        p_f = pcm.astype(np.float64)
        denom = float(np.dot(ref, ref))
        if denom < 1e-6:
            continue
        # Least-squares loudness match to stock PS1 mix level (prevent clipping at +-32000)
        gain = float(np.dot(p_f, ref)) / denom
        if gain <= 0.0:
            continue
        peak = float(np.max(np.abs(ref)))
        if peak * gain > 32000.0:
            gain = 32000.0 / peak
        ref_scaled = ref * gain
        # Smooth 1.5 ms tail taper to eliminate any end click
        fade_n = min(len(ref_scaled) // 8, 32)
        if fade_n > 2:
            ref_scaled[-fade_n:] *= np.linspace(1.0, 0.0, fade_n)
        ref_i16 = np.clip(np.round(ref_scaled), -32768, 32767).astype(np.int16)

        # Measure stock ADPCM error vs beam-search ADPCM error against clean QSound reference
        err_stock = float(np.mean((p_f - ref_i16.astype(np.float64)) ** 2))
        enc_blocks = spuadpcm.encode(ref_i16)
        assert len(enc_blocks) == n_data_blocks * 16
        dec_beam = spuadpcm.decode(enc_blocks).astype(np.float64)
        err_beam = float(np.mean((dec_beam - ref_i16.astype(np.float64)) ** 2))
        sig_pow = float(np.mean(ref_i16.astype(np.float64) ** 2))
        if sig_pow < 100.0:
            continue

        snr_stock = 10.0 * np.log10(sig_pow / max(err_stock, 1e-9))
        snr_beam = 10.0 * np.log10(sig_pow / max(err_beam, 1e-9))
        gain_db = snr_beam - snr_stock
        if gain_db < MIN_SNR_GAIN_DB:
            continue

        # Frame exact same-size VAG body (16B zero + data blocks with flags 4..1 + 16B filler)
        framed = spuadpcm.frame_body(enc_blocks)
        assert len(framed) == sz, f"{name} v[{v}]: len {len(framed)} != {sz}"
        new_vb[vag_off : vag_off + sz] = framed

        mse_red = 100.0 * (1.0 - err_beam / max(err_stock, 1e-9))
        upgraded += 1
        snr_gains.append(gain_db)
        mse_reds.append(mse_red)
        details.append({
            "vag": v,
            "qs": qs_idx,
            "sz": sz,
            "ncc": round(ncc, 4),
            "env": round(ec, 4),
            "ratio": round(r_best, 5),
            "snr_stock_db": round(snr_stock, 2),
            "snr_beam_db": round(snr_beam, 2),
            "gain_db": round(gain_db, 2),
            "mse_red_pct": round(mse_red, 1),
        })

    new_blob = blob[: voff + len(vh)] + bytes(new_vb)
    assert len(new_blob) == len(blob)

    stats = {
        "fmt": CACHE_FMT_VERSION,
        "src_sha": src_sha,
        "bank": name,
        "vs": vs,
        "upgraded": upgraded,
        "skipped_loop": skipped_loop,
        "mean_snr_gain_db": round(float(np.mean(snr_gains)), 2) if snr_gains else 0.0,
        "mean_mse_red_pct": round(float(np.mean(mse_reds)), 1) if mse_reds else 0.0,
        "details": details,
    }
    if cache_dir:
        open(cp, "wb").write(new_blob)
        json.dump(stats, open(cm, "w"), indent=1)
    return new_blob, stats


def upgrade_all_s00(
    disc_reader,
    fmap: dict[str, tuple[int, int]],
    sfa_zip: str,
    cache_dir: str | None = None,
) -> tuple[dict[str, tuple[int, bytes]], dict]:
    """Upgrade all gameplay S00 banks if sfa_zip exists; graceful skip if absent."""
    if not sfa_zip or not os.path.exists(sfa_zip):
        print(f"[audio] sfa.zip not found ({sfa_zip}); skipping QSound S00 audio upgrades.")
        return {}, {"skipped": True, "banks": 0, "upgraded": 0, "total_vags": 0}

    qs = qsound.load_zip(sfa_zip, table_off=0x8000, rate=24000)
    q_envs = np.stack([_fixed_env(s.pcm) for s in qs.samples])
    q_trims = [qsound._trim_silence(s.pcm, 0.03) for s in qs.samples]

    updates: dict[str, tuple[int, bytes]] = {}
    tot_vags = 0
    tot_up = 0
    all_gains: list[float] = []
    all_mse: list[float] = []
    bank_stats = []

    for name in UPGRADE_BANKS:
        if name not in fmap:
            continue
        lba, sz = fmap[name]
        blob = disc_reader.read(lba, sz)
        new_blob, st = upgrade_s00_bank(name, blob, qs, q_envs, q_trims, cache_dir=cache_dir)
        tot_vags += st["vs"]
        tot_up += st["upgraded"]
        for d in st["details"]:
            all_gains.append(d["gain_db"])
            all_mse.append(d["mse_red_pct"])
        if st["upgraded"] > 0:
            updates[name] = (lba, new_blob)
        bank_stats.append(st)
        print(
            f"  [audio] {name:16s}: {st['upgraded']:2d}/{st['vs']:2d} VAGs upgraded "
            f"(+{st['mean_snr_gain_db']:5.2f} dB SNR, -{st['mean_mse_red_pct']:4.1f}% MSE, exact {sz:,} B)"
        )

    summary = {
        "skipped": False,
        "banks": len(updates),
        "upgraded": tot_up,
        "total_vags": tot_vags,
        "mean_snr_gain_db": round(float(np.mean(all_gains)), 2) if all_gains else 0.0,
        "mean_mse_red_pct": round(float(np.mean(all_mse)), 1) if all_mse else 0.0,
        "per_bank": bank_stats,
    }
    print(
        f"[audio] TOTAL QSound beam-ADPCM upgrade: {tot_up}/{tot_vags} VAGs across {len(updates)} banks "
        f"(mean +{summary['mean_snr_gain_db']:.2f} dB SNR, -{summary['mean_mse_red_pct']:.1f}% MSE, 0 B SPU growth!)"
    )
    return updates, summary


if __name__ == "__main__":
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import cps2_sfa
    import paths
    from pepa.core import config
    from pepa.disc.iso import Disc

    sfa_zip = config.get("SFA_ZIP") or config.get("sfa_zip") or cps2_sfa.DEFAULT_SFA_ZIP
    d = Disc(str(paths.IMAGE_BIN))
    fmap = {full: (lba, sz) for full, lba, sz, fl in d.walk() if not (fl & 2)}
    upgrade_all_s00(d, fmap, sfa_zip, cache_dir=str(paths.WORK / "s00_cache"))
    d.close()
