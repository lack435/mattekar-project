"""Secure credential storage for the AC login (ADR 0019).

Two stores, deliberately split:

  * The SECRET -- the account password -- lives in the Windows Credential
    Manager under the target `Mattekar/ac/<profile>`. We never write it to a
    file of ours, never accept it as an MCP tool argument, and never put it on
    a command line we control. The vault is per-user AND per-machine, and we
    persist with CRED_PERSIST_LOCAL_MACHINE, which does not roam -- so a secret
    cannot reach another machine even if the home directory is synced.

  * Everything NON-secret -- which profiles exist, their account/character/
    server, which one is active -- lives in a plain JSON index at
    ~/.mattekar/accounts.json. It is meant to be readable: printing it, diffing
    it, or handing it to a code reviewer exposes nothing.

That split is the whole design. A file holding no secret needs no protection,
and a secret in the OS vault needs no file. It also removes the thing that made
scanners and review harnesses object: there is no longer anything
credential-shaped on disk or in a transcript to find.

Why not roam: two machines sharing one AC account boot each other out of the
world, because a second login for an account disconnects the first. Non-roaming
storage makes that structurally impossible rather than a rule to remember --
each machine is provisioned with its own profile. Two agents on the SAME machine
are a different problem, solved by the lease at the bottom of this file.

Importing this module is safe on any OS. The Windows-only calls are resolved
lazily, so the index, resolution-order and lease logic are unit-testable off
Windows (CI runs those tests on Linux).
"""
import contextlib
import json
import os
import secrets
import socket
import struct
import sys
import time

# ---- locations -------------------------------------------------------------
# The index is non-secret by construction. AC_ACCOUNTS_FILE overrides it (tests
# point it at a temp dir); AC_CREDENTIALS_FILE still names the LEGACY plaintext
# file, which we only ever read, and only to migrate it away.
INDEX_FILE = os.environ.get(
    "AC_ACCOUNTS_FILE",
    os.path.join(os.path.expanduser("~"), ".mattekar", "accounts.json"))
LEGACY_FILE = os.environ.get(
    "AC_CREDENTIALS_FILE",
    os.path.join(os.path.expanduser("~"), ".mattekar", "credentials.json"))

TARGET_PREFIX = "Mattekar/ac/"
CRED_ENV = ("AC_ACCOUNT", "AC_PASSWORD", "AC_CHAR")
PRESENTATION_SCOPE_ENV = ("MATTEKAR_ACCOUNT_SCOPE", "MATTEKAR_INVENTORY_SCOPE")

# A profile label becomes a Credential Manager target name, so keep it to a
# conservative set rather than sanitising after the fact. (It is no longer part of
# any filename -- the lease files are named by bridge instance -- but a target name is
# reason enough on its own.)
_LABEL_OK = set("abcdefghijklmnopqrstuvwxyz0123456789-_")


class CredentialError(Exception):
    """Anything the caller should show the user verbatim."""


def valid_label(profile):
    return bool(profile) and len(profile) <= 64 and set(profile) <= _LABEL_OK


def _require_label(profile):
    if not valid_label(profile):
        raise CredentialError(
            f"invalid profile name {profile!r}: use 1-64 chars of a-z, 0-9, '-' or '_' "
            "(it becomes a vault target and a lock filename)")
    return profile


# ---- the vault (Windows only, resolved lazily) ------------------------------
CRED_TYPE_GENERIC = 1
CRED_PERSIST_LOCAL_MACHINE = 2   # survives reboot; does NOT roam to other machines
_ERROR_NOT_FOUND = 1168

_advapi = None
_structs = None

# Every Cred* call below -- and every other in-repo Credential Manager caller
# (tools/r2_credentials.py, kanboard_api.py, items/meshy_api.py, player_release.py)
# -- runs under this per-user lock. Concurrent Cred* calls from
# separate processes lose updates on Windows: a write or delete returns success,
# then a peer's interleaved read, enumerate or write silently undoes it. A stress
# run of 6 processes left ~75 deleted entries resurrected and dropped fresh writes;
# with every call serialised here it left none. The lock lives in the real home,
# not beside INDEX_FILE, because the vault is per-user however the index is pointed.
VAULT_GUARD_FILE = os.path.join(os.path.expanduser("~"), ".mattekar", "vault.lock")


def vault_lock():
    """Hold this around any Credential Manager call, ours or another tool's."""
    return _file_lock(VAULT_GUARD_FILE, "credential vault lock",
                      "check for a stuck credential tool")


def vault_available():
    """True when the Windows Credential Manager is reachable from here."""
    try:
        _load_vault()
        return True
    except CredentialError:
        return False


def _load_vault():
    """Bind advapi32 on first use. Raises CredentialError off Windows."""
    global _advapi, _structs
    if _advapi is not None:
        return _advapi, _structs
    if os.name != "nt":
        raise CredentialError(
            "the credential vault is Windows-only; on this platform supply "
            "AC_ACCOUNT/AC_PASSWORD/AC_CHAR in the environment instead")
    import ctypes
    from ctypes import wintypes

    class FILETIME(ctypes.Structure):
        _fields_ = [("dwLowDateTime", wintypes.DWORD),
                    ("dwHighDateTime", wintypes.DWORD)]

    class CREDENTIAL(ctypes.Structure):
        _fields_ = [
            ("Flags", wintypes.DWORD),
            ("Type", wintypes.DWORD),
            ("TargetName", wintypes.LPWSTR),
            ("Comment", wintypes.LPWSTR),
            ("LastWritten", FILETIME),
            ("CredentialBlobSize", wintypes.DWORD),
            ("CredentialBlob", ctypes.POINTER(ctypes.c_char)),
            ("Persist", wintypes.DWORD),
            ("AttributeCount", wintypes.DWORD),
            ("Attributes", ctypes.c_void_p),
            ("TargetAlias", wintypes.LPWSTR),
            ("UserName", wintypes.LPWSTR),
        ]

    pcred = ctypes.POINTER(CREDENTIAL)
    adv = ctypes.WinDLL("advapi32", use_last_error=True)
    adv.CredWriteW.argtypes = [pcred, wintypes.DWORD]
    adv.CredWriteW.restype = wintypes.BOOL
    adv.CredReadW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                              ctypes.POINTER(pcred)]
    adv.CredReadW.restype = wintypes.BOOL
    adv.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]
    adv.CredDeleteW.restype = wintypes.BOOL
    adv.CredEnumerateW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD,
                                   ctypes.POINTER(wintypes.DWORD),
                                   ctypes.POINTER(ctypes.POINTER(pcred))]
    adv.CredEnumerateW.restype = wintypes.BOOL
    adv.CredFree.argtypes = [ctypes.c_void_p]
    adv.CredFree.restype = None

    _advapi = adv
    _structs = (ctypes, CREDENTIAL, pcred, FILETIME)
    return _advapi, _structs


def vault_write(profile, account, password):
    """Store one profile's password. Overwrites silently, as CredWriteW does."""
    _require_label(profile)
    if not account or not password:
        raise CredentialError("account and password are both required")
    adv, (ctypes, CREDENTIAL, pcred, FILETIME) = _load_vault()
    blob = password.encode("utf-16-le")
    buf = ctypes.create_string_buffer(blob, len(blob))
    cred = CREDENTIAL(
        Flags=0, Type=CRED_TYPE_GENERIC, TargetName=TARGET_PREFIX + profile,
        Comment="Mattekar AC login (ADR 0019)", LastWritten=FILETIME(),
        CredentialBlobSize=len(blob),
        CredentialBlob=ctypes.cast(buf, ctypes.POINTER(ctypes.c_char)),
        Persist=CRED_PERSIST_LOCAL_MACHINE, AttributeCount=0, Attributes=None,
        TargetAlias=None, UserName=account)
    with vault_lock():
        if not adv.CredWriteW(ctypes.byref(cred), 0):
            raise CredentialError(
                f"CredWriteW failed for {profile!r}: {ctypes.WinError(ctypes.get_last_error())}")


def vault_read(profile):
    """Return (account, password), or (None, None) when the profile is absent."""
    _require_label(profile)
    adv, (ctypes, _c, pcred, _f) = _load_vault()
    out = pcred()
    with vault_lock():
        if not adv.CredReadW(TARGET_PREFIX + profile, CRED_TYPE_GENERIC, 0, ctypes.byref(out)):
            err = ctypes.get_last_error()
            if err == _ERROR_NOT_FOUND:
                return None, None
            raise CredentialError(
                f"CredReadW failed for {profile!r}: {ctypes.WinError(err)}")
    try:
        cred = out.contents
        raw = ctypes.string_at(cred.CredentialBlob, cred.CredentialBlobSize)
        return cred.UserName, raw.decode("utf-16-le")
    finally:
        adv.CredFree(out)


def vault_delete(profile):
    """Remove one profile's secret. True if it existed."""
    _require_label(profile)
    adv, (ctypes, _c, _p, _f) = _load_vault()
    with vault_lock():
        if adv.CredDeleteW(TARGET_PREFIX + profile, CRED_TYPE_GENERIC, 0):
            return True
        err = ctypes.get_last_error()
    if err == _ERROR_NOT_FOUND:
        return False
    raise CredentialError(
        f"CredDeleteW failed for {profile!r}: {ctypes.WinError(err)}")


def vault_list():
    """[(profile, account)] for every stored profile. Never returns a secret --
    CredEnumerateW hands back target and username, and we read nothing else."""
    adv, (ctypes, _c, pcred, _f) = _load_vault()
    count = ctypes.c_ulong()
    arr = ctypes.POINTER(pcred)()
    with vault_lock():
        if not adv.CredEnumerateW(TARGET_PREFIX + "*", 0, ctypes.byref(count),
                                  ctypes.byref(arr)):
            err = ctypes.get_last_error()
            if err == _ERROR_NOT_FOUND:
                return []
            raise CredentialError(f"CredEnumerateW failed: {ctypes.WinError(err)}")
    try:
        found = []
        for i in range(count.value):
            cred = arr[i].contents
            target = cred.TargetName or ""
            if target.startswith(TARGET_PREFIX):
                found.append((target[len(TARGET_PREFIX):], cred.UserName))
        return sorted(found)
    finally:
        adv.CredFree(arr)


# ---- the non-secret index ---------------------------------------------------
DEFAULT_SERVER = "127.0.0.1:9000"


def _current_instance():
    """This checkout's bridge instance (checkout_settings.bridge_instance; 0 when unconfigured)."""
    import checkout_settings
    return checkout_settings.bridge_instance()


def active_profile(index, instance=None):
    """The profile a launch with none named uses: the one this checkout's instance last selected
    (#4718; each checkout keeps its own), else the machine-wide active profile. Instance 0's
    selection IS the machine-wide one, so a single checkout behaves exactly as before."""
    instance = _current_instance() if instance is None else instance
    if instance:
        chosen = index.get("active_by_instance", {}).get(str(instance))
        if isinstance(chosen, str) and chosen in index["profiles"]:
            return chosen
    return index.get("active")


def configured_server(profile=None):
    """The ACE endpoint a launch uses, or None: the requested (else the active) profile's
    non-secret server, else AC_SERVER. resolve() applies it whichever source supplies the
    credentials, so preflight and the launch always agree on the endpoint."""
    index = load_index()
    entry = index["profiles"].get(profile or active_profile(index) or "", {})
    server = entry.get("server")
    if isinstance(server, str) and server:
        return server
    return os.environ.get("AC_SERVER") or None


def configured_client(profile=None):
    """The acclient.exe the requested (else the active) profile names, or None (#8199). A
    custom-DAT server needs its own client copy, whose folder holds that server's DATs, so the
    profile carries it and resolve() passes it to the launch as AC_EXE, over this process's
    own AC_EXE. None leaves the inherited AC_EXE (or ac_login's retail default) in force."""
    index = load_index()
    entry = index["profiles"].get(profile or active_profile(index) or "", {})
    client = entry.get("client")
    return client if isinstance(client, str) and client else None


def default_server():
    """The ACE endpoint when a caller names none: configured_server(), else a local
    server on the default port."""
    return configured_server() or DEFAULT_SERVER


def load_index():
    """Read the index. A missing or corrupt file yields an empty one rather than
    raising: the vault is the source of truth for what exists, and the index is
    recoverable from it."""
    try:
        with open(INDEX_FILE, encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError):
        return {"active": None, "profiles": {}, "active_by_instance": {}}
    if not isinstance(data, dict):
        return {"active": None, "profiles": {}, "active_by_instance": {}}
    profiles = data.get("profiles")
    if not isinstance(profiles, dict):
        profiles = {}
    active = data.get("active")
    by_instance = data.get("active_by_instance")
    if not isinstance(by_instance, dict):
        by_instance = {}
    return {"active": active if isinstance(active, str) else None,
            "profiles": {k: v for k, v in profiles.items() if isinstance(v, dict)},
            "active_by_instance": {k: v for k, v in by_instance.items()
                                   if isinstance(k, str) and isinstance(v, str)}}


def save_index(index):
    """Write the index atomically. Contains no secret, so no special handling."""
    os.makedirs(os.path.dirname(INDEX_FILE), exist_ok=True)
    tmp = f"{INDEX_FILE}.{os.getpid()}.tmp"
    payload = {
        "_README": "Non-secret index of AC login profiles (ADR 0019). Passwords are "
                   "NOT here -- they live in the Windows Credential Manager under "
                   "Mattekar/ac/<profile>. Safe to read, print and review.",
        "active": index.get("active"),
        "profiles": index.get("profiles", {}),
    }
    if index.get("active_by_instance"):
        # The profile each further checkout on this machine last selected (#4718).
        payload["active_by_instance"] = index["active_by_instance"]
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(payload, fh, indent=2)
        fh.write("\n")
    os.replace(tmp, INDEX_FILE)


def _index_locked(change):
    """Run an index read-modify-write under a cross-process lock, so two checkouts selecting or
    editing profiles at once cannot each write back a snapshot missing the other's change."""
    def locked(*args, **kwargs):
        with _file_lock(INDEX_FILE + ".lock", "account index lock", "check for a stuck tool"):
            return change(*args, **kwargs)
    locked.__name__ = change.__name__
    locked.__doc__ = change.__doc__
    return locked


def _require_client(client):
    """A profile's client must be an existing acclient.exe, named by an absolute path, so a
    launch never starts whatever a relative path happens to find, nor another program that
    the client process checks (which look for acclient.exe) would not see."""
    if (not os.path.isabs(client) or not os.path.isfile(client)
            or os.path.basename(client).lower() != "acclient.exe"):
        raise CredentialError(
            f"client {client!r} is not an existing acclient.exe named by an absolute path")
    return os.path.normpath(client)


def _record_profile(index, profile, account, char, server=None, note=None, client=None):
    """Put one profile's non-secret entry into `index` (the caller saves it), making it
    active if it is the first."""
    _require_label(profile)
    if not account or not char:
        raise CredentialError("account and char are both required")
    entry = {"account": account, "char": char}
    if server:
        entry["server"] = server
    if client:
        entry["client"] = _require_client(client)
    if note:
        entry["note"] = note
    index["profiles"][profile] = entry
    if not index.get("active"):
        index["active"] = profile
    return entry


@_index_locked
def put_profile(profile, account, char, server=None, note=None, client=None):
    """Record the non-secret half of a profile, and make it active if it is the
    first one. Does not touch the vault."""
    index = load_index()
    entry = _record_profile(index, profile, account, char, server=server, note=note, client=client)
    save_index(index)
    return entry


@_index_locked
def set_profile_client(profile, client):
    """Set (or, with None, clear) the acclient.exe an existing profile launches (#8199). It
    needs no password, so an agent shell may run it."""
    index = load_index()
    entry = index["profiles"].get(profile)
    if entry is None:
        raise CredentialError(f"no profile {profile!r} in the index")
    if client:
        entry["client"] = _require_client(client)
    else:
        entry.pop("client", None)
    save_index(index)
    return entry


@_index_locked
def store_profile(profile, account, char, password, server=None, note=None, client=None):
    """Write a profile's secret to the vault and its entry to the index under the index lock,
    the lock add_generated_profiles holds while it picks names, so a profile written here and
    one generated at the same moment cannot interleave their vault and index writes.

    client None keeps the profile's current client, read under the lock, so a set-client
    made while `add` waited for its password prompt is not reverted. A kept client whose file
    is gone is refused before the vault write rather than saved to fail at launch."""
    index = load_index()
    if client:
        _require_client(client)  # before the vault write, so a bad path changes nothing
    kept_client = None if client else index["profiles"].get(profile, {}).get("client")
    if kept_client:
        try:
            _require_client(kept_client)
        except CredentialError as exc:
            raise CredentialError(
                f"{exc}; give --client, or clear it first with "
                f"`py tools\\ac_credentials.py set-client {profile} --clear`") from None
    vault_write(profile, account, password)
    entry = _record_profile(index, profile, account, char, server=server, note=note, client=client)
    if kept_client:
        entry["client"] = kept_client
    save_index(index)
    return entry


# ---- generated test accounts (#5049) ------------------------------------------
# The local test server creates an account the first time it is logged into, so a fleet of
# live slices can provision accounts without a human typing each password. The password is
# made here and handed straight to the vault: it is never returned, printed or logged.
GENERATED_MAX_COUNT = 100
GENERATED_NOTE = ("generated test account (#5049); the server creates the account at first "
                  "login, and the character must be created at the character list")
# Letters and digits only: the password reaches the client as its -v argument, where a
# space or quote would need escaping. 24 of 62 symbols is about 143 bits.
_PASSWORD_ALPHABET = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
_PASSWORD_LENGTH = 24
_ACCOUNT_ALPHABET = "abcdefghijklmnopqrstuvwxyz0123456789"
_ACCOUNT_SUFFIX_LENGTH = 10
_ACCOUNT_STEM_LENGTH = 8
# A character name is letters only, so it passes the server's and the creator's name rules;
# four consonant-vowel syllables give 70^4 (about 24 million) names.
_NAME_CONSONANTS = "bdfgklmnprstvz"
_NAME_VOWELS = "aeiou"
_NAME_SYLLABLES = 4


def _random_text(alphabet, length):
    return "".join(secrets.choice(alphabet) for _ in range(length))


def _generated_character_name():
    name = "".join(secrets.choice(_NAME_CONSONANTS) + secrets.choice(_NAME_VOWELS)
                   for _ in range(_NAME_SYLLABLES))
    return name.capitalize()


def _unused(make, taken):
    """A fresh value from `make` that is not in `taken` (compared case-blind), recorded there."""
    while True:
        value = make()
        if value.lower() not in taken:
            taken.add(value.lower())
            return value


def add_generated_profiles(prefix, count, server=None, client=None):
    """Create `count` profiles named `<prefix>-NN`, each with a unique random account, a
    random character name and a random password stored only in the vault.

    Returns the non-secret half of each new profile ({profile, account, char}). Numbers
    already taken by a profile (in the index or the vault) are skipped, never overwritten.
    The index lock is held for the whole batch so two concurrent runs cannot pick the same
    name (store_profile, behind `add`, takes the same lock). Each profile is saved as soon as
    its secret is written, so a failure part-way leaves every profile created so far complete;
    the error says which. A failure, or a crash, between one profile's vault write and its
    index save leaves that secret in the vault without an index entry: the error names it,
    `list` shows it as "not in index", a rerun skips its number, and `remove` clears it."""
    if not isinstance(count, int) or not 1 <= count <= GENERATED_MAX_COUNT:
        raise CredentialError(f"count must be 1-{GENERATED_MAX_COUNT}")
    _require_label(prefix)
    _require_label(f"{prefix}-{count:02d}")
    if client:
        _require_client(client)
    stem = "".join(ch for ch in prefix if ch.isalnum())[:_ACCOUNT_STEM_LENGTH] or "gen"
    created = []
    with _file_lock(INDEX_FILE + ".lock", "account index lock", "check for a stuck tool"):
        index = load_index()
        stored = vault_list()
        taken_profiles = set(index["profiles"]) | {name for name, _account in stored}
        taken_accounts = {str(entry.get("account") or "").lower()
                          for entry in index["profiles"].values()}
        taken_accounts |= {str(account or "").lower() for _name, account in stored}
        taken_chars = {str(entry.get("char") or "").lower() for entry in index["profiles"].values()}
        number = 0
        vault_only = None
        try:
            while len(created) < count:
                number += 1
                profile = f"{prefix}-{number:02d}"
                if profile in taken_profiles:
                    continue
                _require_label(profile)
                account = _unused(
                    lambda: stem + _random_text(_ACCOUNT_ALPHABET, _ACCOUNT_SUFFIX_LENGTH),
                    taken_accounts)
                char = _unused(_generated_character_name, taken_chars)
                vault_write(profile, account, _random_text(_PASSWORD_ALPHABET, _PASSWORD_LENGTH))
                vault_only = profile
                taken_profiles.add(profile)
                _record_profile(index, profile, account, char, server=server, note=GENERATED_NOTE,
                                client=client)
                save_index(index)
                vault_only = None
                created.append({"profile": profile, "account": account, "char": char})
        except (CredentialError, OSError) as exc:
            made = ", ".join(row["profile"] for row in created) or "none"
            detail = f"{exc} (created {len(created)} of {count} first: {made})"
            if vault_only:
                detail += (f"; the vault holds {vault_only!r} but its index entry was not saved "
                           f"-- clear it with: py tools\\ac_credentials.py remove {vault_only}")
            raise CredentialError(detail)
    return created


@_index_locked
def forget_profile(profile):
    """Drop a profile from the index, clearing `active` if it pointed there."""
    index = load_index()
    existed = index["profiles"].pop(profile, None) is not None
    if index.get("active") == profile:
        index["active"] = next(iter(index["profiles"]), None)
    index["active_by_instance"] = {k: v for k, v in index.get("active_by_instance", {}).items()
                                   if v != profile}
    save_index(index)
    return existed


@_index_locked
def select_profile(profile):
    """Make an existing profile the active one for this checkout's instance (#4718): the
    machine-wide active profile for instance 0, that instance's own selection otherwise, so a
    second checkout choosing its account never changes the first one's."""
    index = load_index()
    if profile not in index["profiles"]:
        known = ", ".join(sorted(index["profiles"])) or "(none)"
        raise CredentialError(f"unknown profile {profile!r}; known profiles: {known}")
    instance = _current_instance()
    if instance:
        index.setdefault("active_by_instance", {})[str(instance)] = profile
    else:
        index["active"] = profile
    save_index(index)
    return index["profiles"][profile]


def list_profiles():
    """A merged, secret-free view for humans and MCP callers: what the index
    knows, whether the vault actually holds a secret for it, which is active,
    and who is holding it in-world right now."""
    index = load_index()
    in_vault = {}
    vault_err = None
    try:
        in_vault = dict(vault_list())
    except CredentialError as exc:
        vault_err = str(exc)
    lease = client_lease_holder()
    others = other_instance_leases()
    active = active_profile(index)
    rows = []
    for name in sorted(set(index["profiles"]) | set(in_vault)):
        entry = index["profiles"].get(name, {})
        held = lease if (lease and lease.get("profile") == name) else None
        if held is None:
            held = next((data for data in others.values() if data.get("profile") == name), None)
        rows.append({
            "profile": name,
            "account": entry.get("account") or in_vault.get(name),
            "char": entry.get("char"),
            "server": entry.get("server"),
            "client": entry.get("client"),
            "note": entry.get("note"),
            "active": name == active,
            "has_secret": name in in_vault,
            "in_index": name in index["profiles"],
            "in_use_by": held,
        })
    out = {"active": active, "bridge_instance": _current_instance(), "profiles": rows,
           "index_file": INDEX_FILE, "client_slot": lease}
    if others:
        out["other_instances"] = {str(i): {"profile": d.get("profile"), "account": d.get("account"),
                                           "client_pid": d.get("client_pid")}
                                  for i, d in sorted(others.items())}
    if vault_err:
        out["vault_error"] = vault_err
    if os.path.exists(LEGACY_FILE):
        out["legacy_file_present"] = LEGACY_FILE
        out["next_step"] = ("a legacy plaintext credentials file is still on disk -- "
                            "run `py tools/ac_credentials.py import` to move it into "
                            "the vault and delete it")
    return out


# ---- resolution -------------------------------------------------------------
def resolve(profile=None):
    """Resolve credentials for a launch. Returns (creds, source).

    Order, highest first:
      1. the process environment -- CI and one-off shells keep working, and it
         stays the documented escape hatch when the vault is unavailable --
         unless this is a further checkout (bridge instance > 0) that selected its
         own profile, which then wins (#4718).
      2. the requested profile, else the active one, from vault + index.

    The legacy plaintext file is deliberately NOT a source. It is migrated by
    `tools/ac_credentials.py import` and then deleted; silently reading it would
    leave the plaintext in place forever, which is the thing being removed.
    """
    env = {k: os.environ.get(k) or None for k in CRED_ENV}
    # A further checkout's own selection (select_account under its bridge instance, #4718) beats
    # the environment: AC_ACCOUNT and friends are usually set for the whole user, so they would
    # otherwise log every checkout in as one account, and a second login of an account
    # disconnects the first. Instance 0 keeps the environment first, as before.
    instance = _current_instance()
    own_choice = (load_index().get("active_by_instance", {}).get(str(instance))
                  if instance and not profile else None)
    if all(env.values()) and not own_choice:
        creds = dict(env)
        # Environment credentials still launch at the profile's server: only the login
        # comes from the environment. Before this, such a launch fell back to localhost
        # while preflight reported the profile's server.
        server = configured_server(profile)
        if server:
            creds["AC_SERVER"] = server
        client = configured_client(profile)
        if client:
            creds["AC_EXE"] = client
        return creds, "environment"

    index = load_index()
    name = profile or active_profile(index)
    if not name:
        raise CredentialError(_no_credentials_help())
    if not valid_label(name):
        raise CredentialError(f"invalid profile name {name!r} in the index or request")

    entry = index["profiles"].get(name, {})
    account, password = vault_read(name)
    if not password:
        raise CredentialError(
            f"no secret stored for profile {name!r}. Add it in a terminal with:\n"
            f"    py tools\\ac_credentials.py add {name}\n"
            "(the password is prompted for, so it never reaches a transcript)")

    char = entry.get("char")
    if not char:
        raise CredentialError(
            f"profile {name!r} has a stored secret but no character in the index "
            f"({INDEX_FILE}). Re-add it with `py tools\\ac_credentials.py add {name}`.")

    creds = {"AC_ACCOUNT": entry.get("account") or account,
             "AC_PASSWORD": password,
             "AC_CHAR": char}
    server = configured_server(name)
    if server:
        creds["AC_SERVER"] = server
    client = configured_client(name)
    if client:
        creds["AC_EXE"] = client
    return creds, f"profile:{name}"


def _no_credentials_help():
    msg = ["no AC credentials found.",
           "Add one in a terminal (the password is prompted for, never a tool argument):",
           "    py tools\\ac_credentials.py add <profile>"]
    if os.path.exists(LEGACY_FILE):
        msg.append(f"A legacy plaintext file exists at {LEGACY_FILE} -- "
                   "`py tools\\ac_credentials.py import` moves it into the vault.")
    return "\n".join(msg)


def _derive_presentation_scope(*identity_parts):
    """Return the opaque v1 presentation scope used by achost.

    This intentionally mirrors bridge/tools/achost.cpp over UTF-16 code units,
    including its ASCII-only case fold. The result identifies a local settings
    namespace; it is not a credential and is safe to put in the client lease.
    """
    if not identity_parts or any(not part for part in identity_parts):
        return None
    identity = "\n".join(identity_parts)
    encoded = identity.encode("utf-16le", errors="surrogatepass")
    units = struct.unpack(f"<{len(encoded) // 2}H", encoded)
    value = 14695981039346656037
    for unit in units:
        if ord("A") <= unit <= ord("Z"):
            unit += ord("a") - ord("A")
        value ^= unit
        value = (value * 1099511628211) & 0xffffffffffffffff
    return f"v1-{value:016x}"


def derive_account_presentation_scope(endpoint, account):
    return _derive_presentation_scope(endpoint, account)


def derive_inventory_presentation_scope(endpoint, account, character):
    # Legacy v1 recovery identifier. Issue #981 moved production UE persistence to a
    # live v2 token derived from the opaque account scope + authoritative player id.
    # Keep publishing v1 for one-way manual recovery of pre-v2 preference files; UE
    # deliberately never selects it as a writable scope.
    return _derive_presentation_scope(endpoint, account, character)


# ---- the in-use lease -------------------------------------------------------
# Non-roaming storage stops two MACHINES sharing an account. Two agents on ONE
# machine -- two worktrees, two sessions -- are a separate problem, and this is it.
#
# The protected resource is A BRIDGE INSTANCE'S CLIENT SLOT, not an account and
# not a profile. Each instance has one shared section (Global\AC1Bridge.State.v<N>,
# ".i<n>" appended for instance n > 0, #4238) and so one bridged client. A checkout
# uses instance 0 unless it is configured with its own (checkout_settings.py, #4718),
# so every checkout that has not been given an instance shares instance 0's slot,
# exactly as the single machine-wide slot this used to be. A launch of profile B on
# a slot does not merely compete with profile A -- it would replace A's client.
# Keying the lease per profile would have missed that, and would also have missed
# two profiles that happen to share one account.
#
# Across instances the account is the shared resource instead: a second login for an
# account disconnects the first server-side, so a claim refuses an account another
# instance's live client is using. One machine-wide guard serialises every claim, so
# that check and the write cannot be separated.
#
# Ownership is a token rather than a pid, because the lease must survive being
# handed from the launcher to acclient.exe: the slot is busy for as long as the
# CLIENT lives, not for the length of the call that started it.
LEASE_FILE = os.path.join(os.path.dirname(INDEX_FILE), "active-client.lock")  # instance 0
# A separate never-deleted guard file. Locking the lease file itself would race
# with its own deletion; locking a file nobody unlinks cannot.
GUARD_FILE = LEASE_FILE + ".guard"
_GUARD_TIMEOUT = 30.0   # the section is microseconds; this only bounds a stuck peer


def lease_file(instance):
    """The lease of one instance's client slot: active-client.lock for instance 0 (as it always
    was), active-client.i<n>.lock for instance n (AcLocalSettingsScope.cpp reads the same names)."""
    if not instance:
        return LEASE_FILE
    stem, extension = os.path.splitext(LEASE_FILE)
    return f"{stem}.i{int(instance)}{extension}"


def _lease_path():
    return lease_file(_current_instance())


@contextlib.contextmanager
def _file_lock(path, what, stuck_hint):
    """Hold an exclusive OS lock on `path` (never deleted) ACROSS PROCESSES."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fh = open(path, "a+b")
    try:
        if os.name == "nt":
            import msvcrt
            fh.seek(0)
            # Deliberately NOT LK_LOCK: it retries on a 1-second granularity, so
            # every contended caller waits a whole second for a section that takes
            # microseconds. Poll LK_NBLCK instead, which turns a contended claim
            # into a sub-millisecond wait.
            deadline = time.monotonic() + _GUARD_TIMEOUT
            while True:
                try:
                    msvcrt.locking(fh.fileno(), msvcrt.LK_NBLCK, 1)
                    break
                except OSError:
                    if time.monotonic() >= deadline:
                        raise CredentialError(
                            f"timed out after {_GUARD_TIMEOUT:g}s waiting for the "
                            f"{what} ({path}); another process is holding it -- "
                            f"{stuck_hint}")
                    time.sleep(0.005)
                    fh.seek(0)
        else:
            import fcntl
            # Poll here too rather than a blocking LOCK_EX: a blocking wait would
            # make _GUARD_TIMEOUT a Windows-only promise, and a stuck holder would
            # hang a Linux caller forever with no diagnostic.
            deadline = time.monotonic() + _GUARD_TIMEOUT
            while True:
                try:
                    fcntl.flock(fh.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
                    break
                except OSError:
                    if time.monotonic() >= deadline:
                        raise CredentialError(
                            f"timed out after {_GUARD_TIMEOUT:g}s waiting for the "
                            f"{what} ({path}); another process is holding it -- "
                            f"{stuck_hint}")
                    time.sleep(0.005)
        try:
            yield
        finally:
            if os.name == "nt":
                import msvcrt
                fh.seek(0)
                msvcrt.locking(fh.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                import fcntl
                fcntl.flock(fh.fileno(), fcntl.LOCK_UN)
    except CredentialError:
        raise
    except OSError as exc:
        raise CredentialError(f"could not take the {what}: {exc}")
    finally:
        fh.close()


def _lease_guard():
    """Serialise the whole read-decide-write of the lease ACROSS PROCESSES.

    O_CREAT|O_EXCL alone is not enough, and the two ways it fails are both real:

      * Stale cleanup is not conditional on what was observed. Two claimers each
        see stale L0; A removes it and creates L1; B then runs its already-decided
        remove, deleting A's live L1, and creates L2. Both believe they won.
      * A claimer that has created the file but not yet written it looks *corrupt*
        to a concurrent reader, which then deletes a live claim.

    Holding an OS lock across the entire section closes both, because the decision
    and the write can no longer be separated by another process's actions.
    """
    return _file_lock(GUARD_FILE, "client-slot lock", "check for a stuck launch")


def _machine_id():
    """Windows MachineGuid (survives a PC rename), or None off Windows or when unreadable."""
    if os.name != "nt":
        return None
    try:
        import winreg
        access = winreg.KEY_READ | getattr(winreg, "KEY_WOW64_64KEY", 0)
        with winreg.OpenKey(
            winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Cryptography", 0, access
        ) as key:
            value, _ = winreg.QueryValueEx(key, "MachineGuid")
    except OSError:
        return None
    text = str(value).strip().lower() if value else ""
    return text or None


def lease_on_this_machine(data):
    """True when `data` was written by this machine, even if the PC was renamed."""
    if not isinstance(data, dict):
        return False
    lease_mid = str(data.get("machine_id") or "").strip().lower()
    if lease_mid:
        local_mid = _machine_id()
        if local_mid:
            return lease_mid == local_mid
    return data.get("host") == socket.gethostname()


def _lease_live(data):
    """Is this lease still held? The client pid governs once we have one -- that
    is the whole point of the handoff. Before then the launcher pid does."""
    if not isinstance(data, dict):
        return False
    if not lease_on_this_machine(data):
        # Written under another computer name (or another machine sharing a home directory).
        # Its pids cannot be checked here, so report rather than silently steal the slot.
        return True
    owner = "client" if data.get("client_pid") else "launcher"
    return _pid_matches(data.get(f"{owner}_pid"), data.get(f"{owner}_creation_time"))


def _pid_alive(pid):
    if not isinstance(pid, int) or pid <= 0:
        return False
    if os.name == "nt":
        from win32_support import _pid_alive as win32_pid_alive
        return win32_pid_alive(pid)
    try:
        os.kill(pid, 0)
    except (OSError, ProcessLookupError):
        return False
    return True


def _process_creation_time(pid):
    """Windows FILETIME identity, or None where unavailable (including portable CI)."""
    if os.name != "nt" or not pid:
        return None
    from win32_support import _proc_creation_time
    return _proc_creation_time(pid)


def _pid_matches(pid, creation_time):
    if not _pid_alive(pid):
        return False
    if creation_time is None:
        return True  # Older leases have only a PID; retain their liveness rule.
    current = _process_creation_time(pid)
    # A failed identity query is not proof the holder exited. Never steal its slot.
    return current is None or current == creation_time


def _write_lease_locked(data):
    """Write the lease atomically. Caller MUST hold the guard."""
    path = _lease_path()
    tmp = f"{path}.{os.getpid()}.tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(data, fh, indent=2)
    for attempt in range(5):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:
            # A UE lease read is brief but Windows readers do not share delete,
            # so MoveFileEx can lose the sub-millisecond overlap. The cross-
            # process guard is already held; a bounded retry cannot race a peer.
            if attempt == 4:
                raise
            time.sleep(0.01)


def _read_lease(path=None):
    try:
        with open(path or _lease_path(), encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) else None


def other_instance_leases():
    """{instance: lease} for every OTHER instance whose client slot is live on this machine: the
    clients this checkout must never act on, and the accounts it must not log in again."""
    import checkout_settings
    mine = _current_instance()
    found = {}
    for instance in range(checkout_settings.MAX_INSTANCES):
        if instance == mine:
            continue
        data = _read_lease(lease_file(instance))
        if data is not None and _lease_live(data) and lease_on_this_machine(data):
            found[instance] = data
    return found


def client_lease_holder():
    """Who holds this instance's client slot, or None. A lease whose process is
    gone is stale and reads as free -- a crashed launcher, or a client that has
    since exited, must not strand the slot forever."""
    data = _read_lease()
    if data is None or not _lease_live(data):
        return None
    return data


def _launcher_pid():
    # A refreshable MCP worker acts for the stable front end's lifetime.
    return int(os.environ.get("MATTEKAR_MCP_OWNER_PID", os.getpid()))


def claim_client_lease(profile=None, account=None, what="launch_client",
                       presentation_scopes=None):
    """Take this instance's client slot. Returns (True, info) -- info carries the
    `token` needed to transfer or release it -- or (False, holder).

    The read-decide-write runs under `_lease_guard`, so two racing processes
    cannot both win and a loser cannot delete the winner's record. Keep the token:
    without it only `release_own_unbound_lease` (or the CLI escape hatch) can
    clear what this process claimed.
    """
    if profile is not None:
        _require_label(profile)
    os.makedirs(os.path.dirname(LEASE_FILE), exist_ok=True)
    with _lease_guard():
        held = _read_lease()
        if held is not None and _lease_live(held):
            return False, held
        if account:
            for instance, other in other_instance_leases().items():
                theirs = str(other.get("account") or "").strip().lower()
                # A second login for this account would disconnect that client server-side; a
                # lease that does not say its account (an older one) could be this one.
                if not theirs or theirs == str(account).strip().lower():
                    return False, {**other, "instance": instance, "conflict": "account"}
        # Either free, or stale, or unreadable -- and under the guard those are
        # now the same thing, because nobody else can be mid-write.
        launcher_pid = _launcher_pid()
        info = {"profile": profile, "account": account, "what": what,
                "instance": _current_instance(),
                "launcher_pid": launcher_pid, "client_pid": None,
                "launcher_creation_time": _process_creation_time(launcher_pid),
                "client_creation_time": None,
                "host": socket.gethostname(),
                "computer_name": os.environ.get("COMPUTERNAME") or socket.gethostname(),
                "token": secrets.token_hex(16),
                "claimed_at": int(time.time())}
        machine_id = _machine_id()
        if machine_id:
            info["machine_id"] = machine_id
        if presentation_scopes:
            info["presentation_scopes"] = {
                key: presentation_scopes[key]
                for key in PRESENTATION_SCOPE_ENV
                if presentation_scopes.get(key)
            }
        _write_lease_locked(info)
        return True, info


def transfer_client_lease(token, client_pid, what="acclient"):
    """Hand the slot to the client process once its pid is known. Only the holder
    of `token` may do this, so a stray caller cannot retarget someone's lease.
    Without this the slot would stay bound to the launcher, and the lease would
    die with the MCP server while a character was still in-world."""
    with _lease_guard():
        data = _read_lease()
        if data is None or data.get("token") != token:
            return False
        data["client_pid"] = int(client_pid) if client_pid else None
        data["client_creation_time"] = _process_creation_time(data["client_pid"])
        data["what"] = what
        _write_lease_locked(data)
        return True


def release_own_unbound_lease():
    """Clear a lease this launcher left with no client pid.

    The strand it fixes: a failed launch that could not resolve a client pid
    retains the lease (correctly -- a detached client may have survived) and
    transfers it with `client_pid=None`, so liveness falls back to our own
    launcher pid. The caller does not keep the token, so nothing could release
    it and the server refused its own subsequent launches for as long as it ran
    -- including the `restart_client` that is supposed to be the way out.

    Deliberately narrow. Only a lease that is ours (same launcher, same host) and
    unbound (no client pid) is cleared, and **the caller must first establish
    that no client is running** -- an unbound lease is exactly the state where we
    could not tell, so clearing it while a client lives would let the next launch
    close a live session.
    """
    with _lease_guard():
        data = _read_lease()
        if data is None:
            return False
        if data.get("client_pid") is not None:
            return False
        if not lease_on_this_machine(data):
            return False
        if data.get("launcher_pid") != _launcher_pid():
            return False
        if not _pid_matches(data["launcher_pid"], data.get("launcher_creation_time")):
            return False
        try:
            os.remove(_lease_path())
            return True
        except OSError:
            return False


def release_client_lease(token=None, force=False):
    """Release the slot. Token-checked, so a failed launch cannot delete the lock
    a concurrent winner is holding. `force` is for the operator escape hatch."""
    with _lease_guard():
        data = _read_lease()
        if data is None:
            return False
        if not force and data.get("token") != token:
            return False
        try:
            os.remove(_lease_path())
            return True
        except OSError:
            return False


# ---- migration --------------------------------------------------------------
def import_legacy(profile="default", delete=True):
    """Move the legacy plaintext credentials.json into the vault, then remove it.

    The file is overwritten with zeros before unlinking. That is best effort, not
    a guarantee -- on a journalling or copy-on-write filesystem, or with a shadow
    copy, the old bytes can survive. It is worth doing anyway and worth not
    overstating: the real protection is that the password gets rotated out of a
    plaintext file at all.
    """
    _require_label(profile)
    try:
        with open(LEGACY_FILE, encoding="utf-8") as fh:
            data = json.load(fh)
    except OSError:
        raise CredentialError(f"no legacy credentials file at {LEGACY_FILE}")
    except ValueError as exc:
        raise CredentialError(f"{LEGACY_FILE} is not valid JSON: {exc}")
    if not isinstance(data, dict):
        raise CredentialError(f"{LEGACY_FILE} does not contain a JSON object")

    def pick(*keys):
        for key in keys:
            val = data.get(key)
            if isinstance(val, bool):
                continue
            if isinstance(val, (str, int, float)) and str(val):
                return str(val)
        return None

    account = pick("AC_ACCOUNT", "account")
    password = pick("AC_PASSWORD", "password")
    char = pick("AC_CHAR", "char", "character")
    if not (account and password and char):
        raise CredentialError(
            f"{LEGACY_FILE} is missing one of account/password/char; import it by "
            f"hand with `py tools\\ac_credentials.py add {profile}`")

    store_profile(profile, account, char, password, server=pick("AC_SERVER", "server"),
                  note="imported from the legacy plaintext file")
    removed = False
    if delete:
        try:
            size = os.path.getsize(LEGACY_FILE)
            with open(LEGACY_FILE, "r+b") as fh:
                fh.write(b"\0" * size)
                fh.flush()
                os.fsync(fh.fileno())
            os.remove(LEGACY_FILE)
            removed = True
        except OSError:
            removed = False
    return {"profile": profile, "account": account, "char": char,
            "legacy_removed": removed, "legacy_path": LEGACY_FILE}
