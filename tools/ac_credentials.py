"""Manage AC login profiles from a terminal (ADR 0019).

This is a TERMINAL tool on purpose. The password is read with getpass, so it
never appears in a shell history, a process argument list, or an agent
transcript -- which is exactly what the old `set_credentials` MCP tool could not
avoid, since an MCP tool argument is conversation content by definition.
`add-generated` reads no password at all -- it makes each one in-process and hands
it straight to the vault -- so an agent shell may run it (#5049).

    py tools\\ac_credentials.py list
    py tools\\ac_credentials.py add <profile> [--account A] [--char C] [--server host:port]
                                     [--client <acclient.exe>]
    py tools\\ac_credentials.py add-generated --prefix <p> --count <n> [--server host:port]
                                               [--client <acclient.exe>]
    py tools\\ac_credentials.py set-client <profile> (<acclient.exe> | --clear)
    py tools\\ac_credentials.py select <profile>
    py tools\\ac_credentials.py remove <profile>
    py tools\\ac_credentials.py import [--profile default]
    py tools\\ac_credentials.py check [<profile>]

Secrets go to the Windows Credential Manager; the non-secret index is a plain
JSON file. See stack/credential_store.py for why they are split.
"""
import argparse
from datetime import datetime, timezone
import getpass
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "stack"))
import credential_store as cs  # noqa: E402


def _prompt(label, default=None):
    suffix = f" [{default}]" if default else ""
    while True:
        val = input(f"{label}{suffix}: ").strip() or (default or "")
        if val:
            return val
        print("  required")


def cmd_list(args):
    view = cs.list_profiles()
    rows = view["profiles"]
    if not rows:
        print("No profiles yet. Add one with:  py tools\\ac_credentials.py add <profile>")
    else:
        width = max(len(r["profile"]) for r in rows)
        for row in rows:
            marks = []
            if row["active"]:
                marks.append("active")
            if not row["has_secret"]:
                marks.append("NO SECRET")
            if not row["in_index"]:
                marks.append("not in index")
            held = row["in_use_by"]
            if held:
                marks.append(f"in-world: client pid {held.get('client_pid')} on {held.get('host')}")
            flags = f"  ({', '.join(marks)})" if marks else ""
            print(f"  {row['profile']:<{width}}  account={row['account']} "
                  f"char={row['char']} server={row['server'] or '-'}{flags}")
            if row.get("client"):
                print(f"  {'':<{width}}  client={row['client']}")
    print(f"\nindex : {view['index_file']}  (no passwords -- safe to read)")
    print(f"vault : Windows Credential Manager, {cs.TARGET_PREFIX}<profile>")
    if view.get("vault_error"):
        print(f"WARNING: {view['vault_error']}")
    if view.get("legacy_file_present"):
        print(f"\nLEGACY plaintext file still present: {view['legacy_file_present']}")
        print("  run:  py tools\\ac_credentials.py import")
    return 0


def cmd_add(args):
    profile = args.profile
    if not cs.valid_label(profile):
        print(f"invalid profile name {profile!r}: use a-z, 0-9, '-' or '_'", file=sys.stderr)
        return 2
    existing = cs.load_index()["profiles"].get(profile, {})
    account = args.account or _prompt("AC account", existing.get("account"))
    char = args.char or _prompt("Character name", existing.get("char"))
    server = args.server or existing.get("server")
    password = getpass.getpass("Password (not echoed, not stored in a file): ")
    if not password:
        print("aborted: empty password", file=sys.stderr)
        return 2
    if password != getpass.getpass("Confirm password: "):
        print("aborted: passwords did not match", file=sys.stderr)
        return 2
    try:
        entry = cs.store_profile(profile, account, char, password, server=server,
                                 client=args.client)
    except cs.CredentialError as exc:
        print(f"failed: {exc}", file=sys.stderr)
        return 1
    active = cs.load_index().get("active")
    print(f"saved profile {profile!r}: account={account} char={char} "
          f"server={server or '(default)'}")
    if entry.get("client"):
        print(f"  client -> {entry['client']}")
    print(f"  secret -> Windows Credential Manager ({cs.TARGET_PREFIX}{profile})")
    print(f"  rest   -> {cs.INDEX_FILE}")
    if active == profile:
        print("  this profile is active; launch_client will use it")
    else:
        print(f"  active profile is {active!r}; "
              f"switch with: py tools\\ac_credentials.py select {profile}")
    return 0


def cmd_add_generated(args):
    """Make test accounts for the local server, which creates an account at its first login.
    The passwords are generated and stored in the vault inside this process; none is shown."""
    try:
        rows = cs.add_generated_profiles(args.prefix, args.count, server=args.server,
                                         client=args.client)
    except cs.CredentialError as exc:
        print(f"failed: {exc}", file=sys.stderr)
        return 1
    width = max(len(row["profile"]) for row in rows)
    for row in rows:
        print(f"  {row['profile']:<{width}}  account={row['account']} char={row['char']}")
    print(f"\nsaved {len(rows)} generated profile(s); passwords are in the Windows Credential "
          f"Manager ({cs.TARGET_PREFIX}<profile>) and were not shown")
    print(f"  server : {args.server or '(default)'}; it creates each account at first login")
    print("  char   : not created yet -- create it at the character list "
          "(preworld_creation_operation begin_create, then submit_create with the "
          "profile's char as requested_name and confirm=true)")
    print("  use one: select_account, or py tools\\ac_credentials.py select <profile>")
    return 0


def cmd_set_client(args):
    """Point an existing profile at the acclient.exe its server needs (#8199), or clear it.
    No password is involved, so this is safe from any shell."""
    if bool(args.client) == bool(args.clear):
        print("give either a client path or --clear", file=sys.stderr)
        return 2
    try:
        cs.set_profile_client(args.profile, None if args.clear else args.client)
    except cs.CredentialError as exc:
        print(f"failed: {exc}", file=sys.stderr)
        return 1
    client = cs.configured_client(args.profile)
    print(f"profile {args.profile!r} launches {client or 'the default client (AC_EXE, else retail)'}")
    return 0


def cmd_select(args):
    try:
        entry = cs.select_profile(args.profile)
    except cs.CredentialError as exc:
        print(str(exc), file=sys.stderr)
        return 1
    print(f"active profile is now {args.profile!r} "
          f"(account={entry.get('account')} char={entry.get('char')})")
    return 0


def cmd_remove(args):
    held = cs.client_lease_holder()
    if held and held.get("profile") == args.profile and not args.force:
        print(f"profile {args.profile!r} is in-world (client pid "
              f"{held.get('client_pid')} on {held.get('host')}); close the client "
              "first, or pass --force", file=sys.stderr)
        return 1
    try:
        had_secret = cs.vault_delete(args.profile)
    except cs.CredentialError as exc:
        print(f"failed: {exc}", file=sys.stderr)
        return 1
    in_index = cs.forget_profile(args.profile)
    if not (had_secret or in_index):
        print(f"no such profile {args.profile!r}", file=sys.stderr)
        return 1
    if held and held.get("profile") == args.profile:
        cs.release_client_lease(force=True)
    print(f"removed {args.profile!r} (secret={'yes' if had_secret else 'none'}, "
          f"index={'yes' if in_index else 'none'})")
    return 0


def cmd_import(args):
    try:
        res = cs.import_legacy(args.profile)
    except cs.CredentialError as exc:
        print(str(exc), file=sys.stderr)
        return 1
    print(f"imported {res['account']}/{res['char']} into profile {res['profile']!r}")
    if res["legacy_removed"]:
        print(f"  the plaintext file was overwritten and deleted: {res['legacy_path']}")
        print("  (best effort -- a journalling filesystem or a shadow copy can retain "
              "old bytes; rotate the password if it ever mattered)")
    else:
        print(f"  WARNING: could not delete {res['legacy_path']} -- remove it by hand")
    return 0


def _format_claimed_at(ts):
    if isinstance(ts, (int, float)) and ts > 0:
        return datetime.fromtimestamp(ts, tz=timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
    return "unknown time"


def cmd_slot(args):
    """Show or clear this checkout's client slot (one per bridge instance)."""
    held = cs.client_lease_holder()
    if not held:
        print("client slot: free")
        return 0
    same_machine = cs.lease_on_this_machine(held)
    claimed = _format_claimed_at(held.get("claimed_at"))
    computer = held.get("computer_name") or held.get("host") or "unknown"
    print(f"client slot: HELD by profile={held.get('profile')} "
          f"account={held.get('account')}")
    print(f"  client pid   : {held.get('client_pid')}")
    print(f"  launcher pid : {held.get('launcher_pid')}")
    print(f"  host         : {held.get('host')}  what={held.get('what')}  claimed={claimed}")
    print(f"  lease file   : {cs.lease_file(cs._current_instance())}")
    if not args.release:
        if not same_machine:
            print(f"\nThe lease was written under another computer name ({computer}, claimed {claimed}), "
                  "so this PC cannot tell whether its client still runs.\n"
                  "If you know it is gone (for example after renaming this PC), clear it with:  "
                  "py tools\\ac_credentials.py slot --release --force")
        else:
            print("\nA held slot makes launch_client refuse, so it cannot close a live "
                  "character.\nIf the client is really gone, clear it with:  "
                  "py tools\\ac_credentials.py slot --release")
        return 0
    if not same_machine and not args.force:
        print(f"\nrefusing: the lease was written under another computer name "
              f"({computer}, claimed {claimed}), so this PC cannot tell whether "
              "its client still runs. Pass --force if you know that client is gone "
              "(for example after renaming this PC).",
              file=sys.stderr)
        return 1
    if held.get("client_pid") and not args.force:
        print(f"\nrefusing: the lease names a LIVE client pid "
              f"({held.get('client_pid')}). Close that client first (or use "
              "restart_client), or pass --force if you know it is gone.",
              file=sys.stderr)
        return 1
    if cs.release_client_lease(force=True):
        print("\nreleased; launch_client can take the slot again")
        return 0
    print("\ncould not release the lease", file=sys.stderr)
    return 1


def cmd_check(args):
    if not cs.vault_available():
        print("vault: UNAVAILABLE (not Windows, or advapi32 could not be loaded)")
        return 1
    print("vault: reachable")
    try:
        creds, source = cs.resolve(args.profile)
    except cs.CredentialError as exc:
        print(f"resolve: FAILED\n{exc}", file=sys.stderr)
        return 1
    # Never print the password; prove it resolved by shape only.
    print(f"resolve: ok via {source}")
    print(f"  account={creds['AC_ACCOUNT']} char={creds['AC_CHAR']} "
          f"server={creds.get('AC_SERVER', '(ac_login default)')} "
          f"client={creds.get('AC_EXE', '(AC_EXE, else retail)')}")
    print(f"  password: present ({len(creds['AC_PASSWORD'])} chars, not shown)")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog="ac_credentials",
        description="Manage AC login profiles. Passwords live in the Windows "
                    "Credential Manager and are prompted for, never passed as "
                    "arguments.")
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("list", help="show profiles (no secrets)").set_defaults(fn=cmd_list)

    add = sub.add_parser("add", help="add or update a profile; prompts for the password")
    add.add_argument("profile")
    add.add_argument("--account", help="AC account name (prompted if omitted)")
    add.add_argument("--char", help="character name (prompted if omitted)")
    add.add_argument("--server", help="host:port; defaults to ac_login's AC_SERVER")
    add.add_argument("--client", help="absolute path of the acclient.exe this profile launches; "
                                      "defaults to AC_EXE, else the retail install")
    add.set_defaults(fn=cmd_add)

    gen = sub.add_parser(
        "add-generated",
        help="add <prefix>-NN test profiles with random accounts and vault-only passwords")
    gen.add_argument("--prefix", required=True, help="profile name prefix (a-z, 0-9, '-', '_')")
    gen.add_argument("--count", type=int, required=True,
                     help=f"how many profiles to add (1-{cs.GENERATED_MAX_COUNT})")
    gen.add_argument("--server", help="host:port; defaults to ac_login's AC_SERVER")
    gen.add_argument("--client", help="absolute path of the acclient.exe these profiles launch")
    gen.set_defaults(fn=cmd_add_generated)

    client = sub.add_parser("set-client",
                            help="set or clear the acclient.exe a profile launches (no password)")
    client.add_argument("profile")
    client.add_argument("client", nargs="?", help="absolute path of the acclient.exe")
    client.add_argument("--clear", action="store_true", help="launch the default client again")
    client.set_defaults(fn=cmd_set_client)

    sel = sub.add_parser("select", help="make a profile active")
    sel.add_argument("profile")
    sel.set_defaults(fn=cmd_select)

    rem = sub.add_parser("remove", help="delete a profile's secret and index entry")
    rem.add_argument("profile")
    rem.add_argument("--force", action="store_true", help="remove even if leased")
    rem.set_defaults(fn=cmd_remove)

    imp = sub.add_parser("import", help="migrate the legacy plaintext credentials.json")
    imp.add_argument("--profile", default="default")
    imp.set_defaults(fn=cmd_import)

    slot = sub.add_parser("slot", help="show or clear this checkout's client slot")
    slot.add_argument("--release", action="store_true", help="clear a stuck slot")
    slot.add_argument("--force", action="store_true",
                      help="release even when the lease names a live client pid")
    slot.set_defaults(fn=cmd_slot)

    chk = sub.add_parser("check", help="prove a profile resolves, without printing it")
    chk.add_argument("profile", nargs="?")
    chk.set_defaults(fn=cmd_check)

    args = parser.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
