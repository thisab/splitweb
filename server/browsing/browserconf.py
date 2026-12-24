"""The browser configuration file (--browser-config, D-235): TOML, strict. An unknown key, a wrong
type or a value that would weaken a built-in limit is an error, never ignored."""
import os
import re
import stat
import tomllib
from dataclasses import dataclass, replace

MAX_BYTES = 65536
MAX_LAG_DAYS = 7            # the longest a known update may stay uninstalled (D-235)
REPLACE_HOURS = 24          # the longest a session may keep a replaced browser (phase 5)


class ConfigError(Exception):
    pass


@dataclass(frozen=True)
class BrowserConfig:
    source: str = "pinned"
    backend: str = "shell"
    profile: str = "generic"
    executable: str | None = None
    minimum_version: str | None = None
    state_dir: str | None = None
    max_lag_days: float = MAX_LAG_DAYS
    replace_within_hours: float = REPLACE_HOURS
    mode: str = "managed"       # D-241, D-253: "personal" warns where nothing is known about updates


def _text(v):
    return isinstance(v, str) and 0 < len(v) < 4096 and "\0" not in v


def _path(v):
    return _text(v) and os.path.isabs(v)


def _state(v):
    return _path(v) or _text(v) and v.startswith("./") and ".." not in v.split("/")


def _limit(top):
    return lambda v: isinstance(v, (int, float)) and not isinstance(v, bool) and 0 <= v <= top


KEYS = {
    "browser": {
        "source": (lambda v: v in ("pinned", "system"), '"pinned" or "system"'),
        "backend": (lambda v: v in ("shell", "headed", "headless"), '"shell", "headed" or "headless"'),
        "profile": (lambda v: v in ("debian", "generic", "chrome"), '"debian", "generic" or "chrome"'),
        "mode": (lambda v: v in ("personal", "managed"), '"personal" or "managed"'),
        "executable": (_path, "an absolute path"),
        "minimum_version": (lambda v: _text(v) and re.fullmatch(r"\d{1,6}(\.\d{1,6}){3}", v, re.A),
                            "an upstream version of four numbers"),
        "state_dir": (_state, "an absolute path, or one that begins with ./ (in the configuration file's directory) and has no .."),
    },
    "updates": {
        "max_lag_days": (_limit(MAX_LAG_DAYS), f"a number from 0 to {MAX_LAG_DAYS}"),
        "replace_within_hours": (_limit(REPLACE_HOURS), f"a number from 0 to {REPLACE_HOURS}"),
    },
}


def parse(text):
    try:
        data = tomllib.loads(text)
    except tomllib.TOMLDecodeError as e:
        raise ConfigError(f"not valid TOML: {e}") from e
    out = {}
    for section, body in data.items():
        if section not in KEYS or not isinstance(body, dict):
            raise ConfigError(f"unknown section {section!r}")
        for k, v in body.items():
            if k not in KEYS[section]:
                raise ConfigError(f"unknown key {section}.{k}")
            ok, want = KEYS[section][k]
            if not ok(v):
                raise ConfigError(f"{section}.{k} must be {want}")
            out[k] = v
    conf = BrowserConfig(**out)
    if conf.source == "system" and "profile" not in out:
        raise ConfigError("browser.profile is required with the system source")
    if conf.source == "system" and conf.profile == "generic" and conf.executable is None:
        raise ConfigError("the generic profile needs browser.executable")
    if conf.source == "pinned" and set(out) - {"source", "backend"}:
        raise ConfigError("the pinned source takes no other setting than browser.backend")
    return conf


def load(path):
    """The configuration of a regular file owned by root or by the server's user and writable by nobody else."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
    except OSError as e:
        raise ConfigError(f"cannot be opened: {e.strerror}") from e
    if stat.S_ISDIR(os.fstat(fd).st_mode):
        os.close(fd)
        raise ConfigError("is not a regular file")
    with open(fd, "rb") as f:
        st = os.fstat(f.fileno())
        if not stat.S_ISREG(st.st_mode):
            raise ConfigError("is not a regular file")
        if st.st_uid not in (0, os.geteuid()) or st.st_mode & 0o022:
            raise ConfigError("must belong to root or the server's user and be writable by its owner only")
        data = f.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ConfigError("is too long")
    try:
        conf = parse(data.decode("utf-8"))
    except UnicodeDecodeError as e:
        raise ConfigError("is not UTF-8") from e
    if conf.state_dir and not os.path.isabs(conf.state_dir):    # so that both can be moved together (D-264)
        conf = replace(conf, state_dir=os.path.join(os.path.dirname(os.path.abspath(path)), conf.state_dir[2:]))
    return conf
