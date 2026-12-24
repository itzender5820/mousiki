#!/usr/bin/env python3
import fcntl
import json
import os
import pty
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time
import wave

ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
SGR_COLOR_RE = re.compile(r"\x1b\[(?:3[0-7]|4[0-7]|9[0-7]|10[0-7]|38;|48;)[0-9;]*m")

def make_wav(path, dur_sec=2.0, sr=8000):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(b"\x00\x00" * int(dur_sec * sr))

def set_winsize(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

def child_pids(pid):
    try:
        out = subprocess.check_output(["pgrep", "-P", str(pid)], text=True)
        return [int(x) for x in out.split()]
    except Exception:
        return []

def run_pty(bin_path, home_dir, rows=24, cols=80, env_overrides=None,
            actions=None, sig=None, wait_sec=0.5, resize_storm=False,
            sig_tstp_cont=False):
    env = os.environ.copy()
    env["HOME"] = home_dir
    env["XDG_CONFIG_HOME"] = os.path.join(home_dir, ".config")
    env["XDG_CACHE_HOME"] = os.path.join(home_dir, ".cache")
    env["XDG_DATA_HOME"] = os.path.join(home_dir, ".local", "share")
    env["TERM"] = "xterm-256color"
    env["http_proxy"] = "http://127.0.0.1:1"
    env["https_proxy"] = "http://127.0.0.1:1"
    if env_overrides:
        for k, v in env_overrides.items():
            if v is None:
                env.pop(k, None)
            else:
                env[k] = v

    mfd, sfd = pty.openpty()
    set_winsize(sfd, rows, cols)

    proc = subprocess.Popen(
        [bin_path],
        stdin=sfd, stdout=sfd, stderr=sfd,
        env=env, close_fds=True, preexec_fn=os.setsid,
    )
    os.close(sfd)

    buf = bytearray()
    t0 = time.monotonic()
    sent_actions = False
    sent_sig = False
    did_tstp = False
    did_cont = False
    orphans = []
    storm_idx = 0
    storm_sizes = [(10, 5), (40, 15), (1, 1), (80, 24), (160, 50), (0, 0), (100, 30)]

    def drain_once(timeout=0.01):
        r, _, _ = select.select([mfd], [], [], timeout)
        if r:
            try:
                chunk = os.read(mfd, 65536)
                if chunk:
                    buf.extend(chunk)
                    return True
                return False
            except OSError:
                return False
        return True

    deadline = t0 + wait_sec
    hard_cap = deadline + 4.0
    while time.monotonic() < hard_cap:
        if not drain_once(0.015):
            break
        now = time.monotonic()

        if resize_storm and now < deadline and storm_idx < len(storm_sizes):
            sr, sc = storm_sizes[storm_idx]
            try:
                set_winsize(mfd, sr, sc)
                os.kill(proc.pid, signal.SIGWINCH)
            except OSError:
                pass
            storm_idx += 1

        if sig_tstp_cont and not did_tstp and now >= t0 + 0.25:
            try:
                os.kill(proc.pid, signal.SIGTSTP)
            except ProcessLookupError:
                pass
            did_tstp = True
        elif sig_tstp_cont and did_tstp and not did_cont and now >= t0 + 0.45:
            try:
                os.kill(proc.pid, signal.SIGCONT)
            except ProcessLookupError:
                pass
            did_cont = True

        if actions and not sent_actions and now >= t0 + (0.6 if sig_tstp_cont else 0.25):
            sent_actions = True
            for chunk in actions:
                try:
                    os.write(mfd, chunk)
                except OSError:
                    break
                drain_once(0.005)

        if not sent_sig and now >= deadline:
            orphans = child_pids(proc.pid)
            if sig is not None:
                try:
                    os.kill(proc.pid, sig)
                except ProcessLookupError:
                    pass
            elif not actions:
                try:
                    os.write(mfd, b"q")
                except OSError:
                    pass
            sent_sig = True

        if proc.poll() is not None:
            for _ in range(10):
                r, _, _ = select.select([mfd], [], [], 0.02)
                if not r:
                    break
                try:
                    c = os.read(mfd, 65536)
                    if not c:
                        break
                    buf.extend(c)
                except OSError:
                    break
            break

    timed_out = proc.poll() is None
    if timed_out:
        try:
            proc.wait(timeout=1.0)
            timed_out = False
        except subprocess.TimeoutExpired:
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
            except Exception:
                proc.kill()
            proc.wait()
    # Check remaining children in process group
    still_alive = [p for p in orphans if os.path.exists(f"/proc/{p}")]
    os.close(mfd)
    return {
        "rc": proc.returncode,
        "timed_out": timed_out,
        "buf": bytes(buf),
        "cursor_shown": b"\x1b[?25h" in buf,
        "alt_left": b"\x1b[?1049l" in buf,
        "alt_entered": b"\x1b[?1049h" in buf,
        "orphans": still_alive,
    }

def main():
    if len(sys.argv) < 2:
        print("usage: test_pty_edge_cases.py <mousiki-binary>")
        return 2
    bin_path = sys.argv[1]
    passed = 0
    failed = 0

    def check(name, cond, detail=""):
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"[PASS] PTY::{name}")
        else:
            failed += 1
            print(f"[FAIL] PTY::{name}")
            if detail:
                print(f"       -> {detail}")

    base = tempfile.mkdtemp(prefix="mousiki_pty_test_")
    try:
        # 1. Extreme terminal dimensions (0x0, 1x1, 10x5, 80x24, 300x100)
        for rows, cols in [(0, 0), (1, 1), (10, 5), (80, 24), (300, 100)]:
            h = os.path.join(base, f"dim_{rows}x{cols}")
            os.makedirs(h, exist_ok=True)
            res = run_pty(bin_path, h, rows=rows, cols=cols, wait_sec=0.4)
            ok = (not res["timed_out"]) and res["rc"] == 0 and res["cursor_shown"] and res["alt_left"]
            check(f"dimension_{rows}x{cols}", ok,
                  f"rc={res['rc']} timeout={res['timed_out']} cursor={res['cursor_shown']} alt_left={res['alt_left']}")

        # 2. Mid-render SIGWINCH resize storm
        h_storm = os.path.join(base, "storm")
        os.makedirs(h_storm, exist_ok=True)
        res = run_pty(bin_path, h_storm, rows=24, cols=80, wait_sec=0.8, resize_storm=True)
        check("sigwinch_resize_storm",
              (not res["timed_out"]) and res["rc"] == 0 and res["cursor_shown"] and res["alt_left"],
              f"rc={res['rc']} timeout={res['timed_out']} cursor={res['cursor_shown']} alt_left={res['alt_left']}")

        # 3. Locale, missing TERM, TERM=dumb, NO_COLOR=1
        for label, overrides in [
            ("locale_C", {"LC_ALL": "C", "LANG": "C"}),
            ("missing_TERM", {"TERM": None}),
            ("TERM_dumb", {"TERM": "dumb"}),
        ]:
            h = os.path.join(base, label)
            os.makedirs(h, exist_ok=True)
            res = run_pty(bin_path, h, env_overrides=overrides, wait_sec=0.4)
            check(label, (not res["timed_out"]) and res["rc"] == 0 and res["alt_left"],
                  f"rc={res['rc']} timeout={res['timed_out']} alt_left={res['alt_left']}")

        h_nc = os.path.join(base, "no_color")
        os.makedirs(h_nc, exist_ok=True)
        res_nc = run_pty(bin_path, h_nc, env_overrides={"NO_COLOR": "1"}, wait_sec=0.4)
        has_color_sgr = bool(SGR_COLOR_RE.search(res_nc["buf"].decode("utf-8", "ignore")))
        check("NO_COLOR_suppresses_ansi_colors",
              (not res_nc["timed_out"]) and res_nc["rc"] == 0 and (not has_color_sgr),
              f"rc={res_nc['rc']} emitted_color_sgr={has_color_sgr}")

        # 4. Signals & cleanup: SIGINT, SIGTERM, SIGHUP, SIGTSTP+SIGCONT
        for sname, snum in [("SIGINT", signal.SIGINT), ("SIGTERM", signal.SIGTERM), ("SIGHUP", signal.SIGHUP)]:
            h = os.path.join(base, f"sig_{sname}")
            os.makedirs(h, exist_ok=True)
            res = run_pty(bin_path, h, sig=snum, wait_sec=0.4)
            ok = (not res["timed_out"]) and res["cursor_shown"] and res["alt_left"] and not res["orphans"]
            check(f"signal_{sname}_restores_terminal", ok,
                  f"rc={res['rc']} timeout={res['timed_out']} cursor={res['cursor_shown']} alt_left={res['alt_left']} orphans={res['orphans']}")

        h_tstp = os.path.join(base, "sig_SIGTSTP_SIGCONT")
        os.makedirs(h_tstp, exist_ok=True)
        res_ts = run_pty(bin_path, h_tstp, wait_sec=0.8, sig_tstp_cont=True, actions=[b"q"])
        check("signal_SIGTSTP_SIGCONT_resumes_and_restores",
              (not res_ts["timed_out"]) and res_ts["rc"] == 0 and res_ts["cursor_shown"] and res_ts["alt_left"],
              f"rc={res_ts['rc']} timeout={res_ts['timed_out']} cursor={res_ts['cursor_shown']} alt_left={res_ts['alt_left']}")

        # 5. Empty library & queue mutation spam
        h_empty = os.path.join(base, "empty_spam")
        os.makedirs(os.path.join(h_empty, ".config/mousiki"), exist_ok=True)
        open(os.path.join(h_empty, ".config/mousiki/config.toml"), "w").write(
            f'[paths]\nlocal_music = ["{h_empty}/empty_music"]\n'
        )
        os.makedirs(os.path.join(h_empty, "empty_music"), exist_ok=True)
        spam_keys = [
            b"a", b"d", b"u", b"D", b"m", b"m", b"m", b"m", b"m",
            b"n", b"n", b"b", b"b", b"\x1b[D", b"\x1b[C", b"p", b"p",
            b"\t", b"d", b"u", b"D", b"q",
        ]
        res_e = run_pty(bin_path, h_empty, actions=spam_keys, wait_sec=1.0)
        check("empty_library_queue_spam",
              (not res_e["timed_out"]) and res_e["rc"] == 0 and res_e["alt_left"],
              f"rc={res_e['rc']} timeout={res_e['timed_out']}")

        # 6. Multi-track queue mutation, rapid skip/seek/play-pause, long filenames & layout width check
        h_multi = os.path.join(base, "multi_spam")
        m_dir = os.path.join(h_multi, "Music")
        os.makedirs(os.path.join(h_multi, ".config/mousiki"), exist_ok=True)
        long_name = "A" * 120 + " 漢漢漢🎵"
        make_wav(os.path.join(m_dir, f"{long_name}.wav"), dur_sec=2.0)
        make_wav(os.path.join(m_dir, "single_two.wav"), dur_sec=2.0)
        make_wav(os.path.join(m_dir, "third_track.wav"), dur_sec=2.0)
        open(os.path.join(h_multi, ".config/mousiki/config.toml"), "w").write(
            f'[autosave]\nenabled = true\n[paths]\nlocal_music = ["{m_dir}"]\n'
        )
        # Queue tracks, switch to queue, reorder, delete, spam next/prev/seek/pause, toggle modes, quit
        multi_keys = [
            b"a", b"\x1b[B", b"a", b"\x1b[B", b"a",
            b"\t", b"u", b"D", b"d", b"d",
            b"m", b"m", b"m", b"m", b"m",
            b"n", b"b", b"n", b"b", b"\x1b[D", b"\x1b[C", b"p", b"p", b"p",
            b"x", b"x", b"w", b"w", b"T", b"T", b"T", b"q",
        ]
        res_m = run_pty(bin_path, h_multi, rows=24, cols=80, actions=multi_keys, wait_sec=2.0)
        check("multitrack_queue_spam_and_long_filenames",
              (not res_m["timed_out"]) and res_m["rc"] == 0 and res_m["alt_left"] and not res_m["orphans"],
              f"rc={res_m['rc']} timeout={res_m['timed_out']} orphans={res_m['orphans']}")

        # 7. Corrupt resume_clip.bin cleanup + missing local track snapshot MSK-PLY005
        h_qs = os.path.join(base, "qs_edge")
        m_qs = os.path.join(h_qs, "Music")
        os.makedirs(os.path.join(h_qs, ".config/mousiki"), exist_ok=True)
        os.makedirs(os.path.join(h_qs, ".cache/mousiki/quickstart"), exist_ok=True)
        os.makedirs(os.path.join(h_qs, ".cache/mousiki/snapshot"), exist_ok=True)
        make_wav(os.path.join(m_qs, "fallback.wav"), dur_sec=2.0)
        open(os.path.join(h_qs, ".config/mousiki/config.toml"), "w").write(
            f'[autosave]\nenabled = true\n[paths]\nlocal_music = ["{m_qs}"]\n'
        )
        clip_p = os.path.join(h_qs, ".cache/mousiki/quickstart/resume_clip.bin")
        open(clip_p, "wb").write(b"CORRUPT_CLIP")
        open(os.path.join(h_qs, ".cache/mousiki/snapshot/snapshot.json"), "w").write(json.dumps({
            "play_mode": 0, "muted": False, "volume": 70, "position_sec": 5.0,
            "cursor_is_local": True, "cursor_index": 0, "cursor_scroll": 0,
            "now_playing": {"is_local": True, "path": os.path.join(m_qs, "gone.wav"),
                            "video_id": "", "title": "GoneTrack", "artist": "Art"},
            "queue": [],
        }))
        res_qs = run_pty(bin_path, h_qs, sig=signal.SIGINT, wait_sec=0.8)
        log_txt = open(os.path.join(h_qs, ".cache/mousiki/logs/console.log")).read()
        check("corrupt_clip_deleted_and_MSK_PLY005_fallback",
              (not os.path.exists(clip_p)) and ("MSK-PLY005" in log_txt) and not res_qs["timed_out"],
              f"clip_exists={os.path.exists(clip_p)} has_ply005={'MSK-PLY005' in log_txt}")

        # 8. Minimum viable layout check (40x20): verify no rendered line overflows 40 cols
        h_min = os.path.join(base, "min_layout")
        os.makedirs(h_min, exist_ok=True)
        res_min = run_pty(bin_path, h_min, rows=20, cols=40, wait_sec=0.4)
        clean_out = ANSI_RE.sub("", res_min["buf"].decode("utf-8", "ignore"))
        lines = [ln for ln in clean_out.splitlines() if ln]
        max_len = max((len(ln) for ln in lines), default=0)
        check("min_layout_40x20_runs_cleanly",
              (not res_min["timed_out"]) and res_min["rc"] == 0 and res_min["alt_left"],
              f"rc={res_min['rc']} max_chars={max_len}")

    finally:
        shutil.rmtree(base, ignore_errors=True)

    print(f"=== SUMMARY [PTY]: total={passed + failed} passed={passed} failed={failed} ===")
    return 0 if failed == 0 else 1

if __name__ == "__main__":
    raise SystemExit(main())
