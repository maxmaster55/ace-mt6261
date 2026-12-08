#!/usr/bin/env python3
"""Convert videos for the Ace MT6261D player (aceplayer.bin).

Writes an MJPEG MP4 (320x240 landscape or 240x320 portrait, 15 fps by
default, faststart, no audio track) plus a sidecar audio file next to it with
the same name, which the player plays through the firmware audio API (the
firmware cannot play the audio track inside an .mp4/.3gp):

  <name>.amr  the source's AMR-NB track copied as is (3GP phone recordings)
  <name>.mp3  everything else: CBR MP3, mono, 22.05 kHz by default

The firmware cannot change the playback rate, so for every other speed the
player offers there is also a pitch-preserving time-stretched copy (ffmpeg
atempo), duration / speed long, which the player plays at that speed:

  <name>.s050.<ext>  <name>.s150.<ext>  <name>.s200.<ext>

<ext> is amr when the source is AMR-NB and this ffmpeg has the
libopencore_amrnb encoder, else mp3 (same settings as the 1x MP3).

    ace_convert.py in.mkv out.mp4            one file
    ace_convert.py in_dir/ out_dir/          every video in in_dir (batch)
"""

import argparse
import os
import shutil
import subprocess
import sys

VIDEO_EXTS = {".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".3gp", ".3g2", ".flv",
              ".wmv", ".mpg", ".mpeg", ".ts", ".m2ts", ".ogv"}
SIDECAR_EXTS = (".mp3", ".amr")
# Speeds other than 1x the player offers (src/player_core.c ace_speed_levels,
# speed_q4 / 16); each gets a stretched sidecar named by speed_tag().
SPEEDS = (0.5, 1.5, 2.0)
ATEMPO_MIN, ATEMPO_MAX = 0.5, 2.0   # range every ffmpeg's atempo accepts per instance


def speed_tag(speed):
    """File tag of a speed, e.g. 1.5 -> "s150" (src/av_sync.c ace_av_sidecar_ext)."""
    return f"s{round(speed * 100):03d}"


def atempo_chain(speed):
    """atempo filters whose product is speed, each within ATEMPO_MIN..MAX."""
    parts = []
    while speed > ATEMPO_MAX:
        parts.append(ATEMPO_MAX)
        speed /= ATEMPO_MAX
    while speed < ATEMPO_MIN:
        parts.append(ATEMPO_MIN)
        speed /= ATEMPO_MIN
    parts.append(speed)
    return ",".join(f"atempo={f:.6g}" for f in parts)


def has_encoder(ffmpeg, name):
    r = subprocess.run([ffmpeg, "-hide_banner", "-encoders"], capture_output=True, text=True, check=False)
    return r.returncode == 0 and any(line.split()[1:2] == [name] for line in r.stdout.splitlines())


def sidecar_names(base):
    """Every sidecar path the player could pick up for this video."""
    return [base + t + ext for t in [""] + ["." + speed_tag(s) for s in SPEEDS] for ext in SIDECAR_EXTS]


def probe_audio_codec(ffprobe, path):
    """Codec name of the first audio stream, "" if none, None if unknown."""
    if not ffprobe:
        return None
    r = subprocess.run([ffprobe, "-v", "error", "-select_streams", "a:0",
                        "-show_entries", "stream=codec_name", "-of", "csv=p=0", path],
                       capture_output=True, text=True, check=False)
    if r.returncode != 0:
        return None
    return r.stdout.strip().splitlines()[0] if r.stdout.strip() else ""


def mp3_output(args, side, af):
    # Pure CBR stream (no ID3, no Xing/Info frame) so byte seeks are exact.
    return ["-af", af, "-c:a", "libmp3lame", "-b:a", args.audio_bitrate, "-ar", str(args.audio_rate),
            "-ac", "1", "-write_xing", "0", "-id3v2_version", "0", "-write_id3v1", "0",
            "-f", "mp3", side]


def build_command(ffmpeg, src, dst, codec, args, amr_encoder=False):
    """One ffmpeg run writing the video and, if there is audio, its sidecars
    (1x and one per SPEEDS). Returns (cmd, [sidecar paths])."""
    w, h = (240, 320) if args.portrait else (320, 240)
    vf = f"scale={w}:{h}:force_original_aspect_ratio=decrease,pad={w}:{h}:(ow-iw)/2:(oh-ih)/2:black"
    cmd = [ffmpeg, "-y", "-nostdin"]
    if args.quiet:
        cmd += ["-hide_banner", "-loglevel", "error", "-nostats"]
    cmd += ["-i", src]
    if not args.sidecars_only:      # the player decodes H.263 3GP itself: keep that video as is
        cmd += ["-map", "0:v:0", "-vf", vf, "-r", str(args.fps),
                "-c:v", "mjpeg", "-q:v", str(args.quality), "-pix_fmt", "yuvj420p",
                "-an", "-movflags", "+faststart", dst]
    if args.no_audio or codec == "":
        return (cmd, []) if not args.sidecars_only else ([], [])
    base = os.path.splitext(dst)[0]
    audio = ["-map", "0:a:0", "-vn", "-map_metadata", "-1"]
    pad = "aresample=async=1:first_pts=0"   # pad the start: audio lines up with video time 0
    sides = []
    if codec == "amr_nb":
        sides.append(base + ".amr")
        cmd += audio + ["-c:a", "copy", "-f", "amr", sides[-1]]
    else:
        sides.append(base + ".mp3")
        cmd += audio + mp3_output(args, sides[-1], pad)
    for speed in SPEEDS:
        tempo = f"{pad},{atempo_chain(speed)}"
        if codec == "amr_nb" and amr_encoder:
            sides.append(f"{base}.{speed_tag(speed)}.amr")
            cmd += audio + ["-af", tempo, "-c:a", "libopencore_amrnb", "-ar", "8000", "-ac", "1",
                            "-b:a", "12.2k", "-f", "amr", sides[-1]]
        else:
            sides.append(f"{base}.{speed_tag(speed)}.mp3")
            cmd += audio + mp3_output(args, sides[-1], tempo)
    return cmd, sides


def convert(ffmpeg, ffprobe, src, dst, args):
    codec = None if args.no_audio else probe_audio_codec(ffprobe, src)
    amr_enc = codec == "amr_nb" and has_encoder(ffmpeg, "libopencore_amrnb")
    cmd, sides = build_command(ffmpeg, src, dst, codec, args, amr_enc)
    if not cmd:
        if not args.quiet:
            print(f"-> {src}: no audio, nothing to write")
        return 0
    if not args.quiet:
        print("Running:", " ".join(cmd))
    rc = subprocess.run(cmd, check=False).returncode
    if rc != 0:
        print(f"ffmpeg failed ({rc}): {src}", file=sys.stderr)
        return rc
    # the player prefers .mp3 over .amr: drop stale sidecars of the other kind
    for stale in sidecar_names(os.path.splitext(dst)[0]):
        if stale not in sides and os.path.exists(stale):
            os.remove(stale)
    if not args.quiet:
        print(f"-> {dst}" + (" + " + ", ".join(sides) if sides else " (no audio)"))
    return 0


def batch(ffmpeg, ffprobe, in_dir, out_dir, args):
    os.makedirs(out_dir, exist_ok=True)
    names = sorted(n for n in os.listdir(in_dir)
                   if os.path.splitext(n)[1].lower() in VIDEO_EXTS
                   and os.path.isfile(os.path.join(in_dir, n)))
    if not names:
        print(f"no videos in {in_dir}", file=sys.stderr)
        return 1
    failed = 0
    for i, n in enumerate(names, 1):
        dst = os.path.join(out_dir, os.path.splitext(n)[0] + (os.path.splitext(n)[1] if args.sidecars_only else ".mp4"))
        print(f"[{i}/{len(names)}] {n}")
        if not args.sidecars_only and os.path.abspath(dst) == os.path.abspath(os.path.join(in_dir, n)):
            print("  skipped: output would overwrite the input", file=sys.stderr)
            failed += 1
            continue
        failed += convert(ffmpeg, ffprobe, os.path.join(in_dir, n), dst, args) != 0
    print(f"{len(names) - failed}/{len(names)} converted")
    return 1 if failed else 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Convert video to Ace MT6261D MJPEG MP4 + sidecar audio")
    ap.add_argument("input", help="Input video file, or a directory (batch)")
    ap.add_argument("output", help="Output .mp4 path, or the output directory in batch mode")
    ap.add_argument("--portrait", action="store_true", help="Target 240x320 portrait instead of 320x240 landscape")
    ap.add_argument("--fps", type=int, default=15, help="Frame rate (default: 15)")
    ap.add_argument("--quality", type=int, default=7, help="MJPEG qscale 2..15 (lower=better, default: 7)")
    ap.add_argument("--audio-bitrate", default="64k", help="MP3 sidecar bitrate, CBR (default: 64k)")
    ap.add_argument("--audio-rate", type=int, default=22050, choices=(22050, 44100),
                    help="MP3 sidecar sample rate (default: 22050)")
    ap.add_argument("--no-audio", action="store_true", help="Do not write sidecar audio files")
    ap.add_argument("--sidecars-only", action="store_true",
                    help="Keep the video untouched (e.g. H.263 3GP, which the player decodes) and only write the "
                         "audio sidecars next to OUTPUT (same name, sidecar extensions); OUTPUT may equal INPUT")
    ap.add_argument("--quiet", action="store_true", help="Only print errors (and batch progress)")
    args = ap.parse_args()

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        print("ffmpeg not found on PATH.", file=sys.stderr)
        return 1
    ffprobe = shutil.which("ffprobe")   # without it every audio track becomes MP3

    if os.path.isdir(args.input):
        return batch(ffmpeg, ffprobe, args.input, args.output, args)
    return convert(ffmpeg, ffprobe, args.input, args.output, args)


if __name__ == "__main__":
    raise SystemExit(main())
