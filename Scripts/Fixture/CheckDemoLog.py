#!/usr/bin/env python3
"""Asserts the fixture demo outcome from a logcat dump (threadtime format).

Native lines (tag TXMS) exist only in Debug builds; the fixture Manager (tag
TXMS.FixtureManager) and the fixture game (tag TXMS.FixtureGame) log in every mode, so
Production is checked from the Manager side plus the absence of any TXMS line.
"""
import argparse
import json
import re
import sys
from pathlib import Path

linePattern = re.compile(r"^\S+\s+\S+\s+(\d+)\s+(\d+)\s+\w\s+(\S+?)\s*: (.*)$")


class DemoLog:
    def __init__(self, path):
        self.entries = []
        for line in Path(path).read_text(errors="replace").splitlines():
            match = linePattern.match(line)
            if match:
                self.entries.append((int(match[1]), match[3], match[4]))

    def Messages(self, tag, pid=None):
        return [message for entryPid, entryTag, message in self.entries
                if entryTag == tag and (pid is None or entryPid == pid)]

    def Find(self, tag, pattern, pid=None):
        return [re.search(pattern, message) for message in self.Messages(tag, pid) if re.search(pattern, message)]


class Checker:
    def __init__(self):
        self.results = []

    def Expect(self, condition, description):
        self.results.append((bool(condition), description))
        return bool(condition)

    def Report(self):
        for passed, description in self.results:
            print(f"{'PASS' if passed else 'FAIL'} {description}")
        failures = sum(not passed for passed, _ in self.results)
        print(f"{len(self.results) - failures}/{len(self.results)} checks passed")
        return failures == 0


def GamePid(log, checker):
    created = log.Find("TXMS.FixtureGame", r"application created pid=(\d+)")
    checker.Expect(len(created) == 1, "fixture game started exactly once")
    return int(created[-1][1]) if created else -1


def CheckHappy(log, arguments, checker, identity):
    debug = arguments.mode != "production"
    gamePid = GamePid(log, checker)
    native = log.Messages("TXMS", gamePid)

    if debug:
        checker.Expect(sum("initialize call=1 starting bootstrap" in m for m in native) == 1,
                       "init call #1 starts the bootstrap")
        checker.Expect(sum("initialize call=2 ignored" in m for m in native) == 1,
                       "init call #2 (MainActivity) is ignored")
        checker.Expect(not any("initialize call=3" in m for m in native), "no third init call")
        checker.Expect(sum(f"bootstrap started pid={gamePid} " in m for m in native) == 1,
                       f"exactly one bootstrap in pid {gamePid}")
        expectedIdentity = (f"identity package={identity['package']} versionName={identity['versionName']} "
                            f"versionCode={identity['versionCode']}")
        checker.Expect(expectedIdentity in native, f"Native read app identity: {expectedIdentity}")
        checker.Expect(any("manager connected generation=1 package=TXMS.Fixture.Manager signers=1 verdict=trusted"
                           in m for m in native), "Native verified Manager package and certificate")
        checker.Expect("handshake generation=1 reply=1" in native, "IPC protocol v1 handshake accepted")
        checker.Expect("bootstrap phase=manager-ready" in native, "bootstrap reached manager-ready")
        checker.Expect(not any("process terminating" in m for m in native), "no termination")
    else:
        checker.Expect(not native, "Production emits no TXMS log lines (compile-out)")

    services = log.Find("TXMS.FixtureManager", r"service created servicePid=(\d+)")
    managerPid = int(services[0][1]) if services else -1
    checker.Expect(managerPid > 0 and managerPid != gamePid,
                   f"Binder test service runs in a separate process (game {gamePid}, manager {managerPid})")
    handshakes = log.Find("TXMS.FixtureManager", rf"handshake callerPid={gamePid} .*", managerPid)
    checker.Expect(len(handshakes) == 1, "Manager saw exactly one handshake from the game process")
    if handshakes:
        text = handshakes[0][0]
        checker.Expect(f"package={identity['package']} versionName={identity['versionName']} "
                       f"versionCode={identity['versionCode']}" in text, "handshake carried the same app identity")
        checker.Expect("clientProtocol=1 count=1 decision=accepted" in text,
                       "Manager accepted caller UID/package/certificate")
    checker.Expect(log.Find("TXMS.FixtureManager", rf"callback delivered callerPid={gamePid} "),
                   "Manager -> game callback delivered")
    return gamePid


def CheckReconnect(log, arguments, checker, gamePid):
    debug = arguments.mode != "production"
    services = log.Find("TXMS.FixtureManager", r"service created servicePid=(\d+)")
    checker.Expect(len(services) >= 1, "Manager service restarted after its process was killed")
    if services:
        newPid = int(services[-1][1])
        handshakes = log.Find("TXMS.FixtureManager", rf"handshake callerPid={gamePid} .*decision=accepted", newPid)
        checker.Expect(len(handshakes) == 1, "game re-handshook with the restarted Manager")
    native = log.Messages("TXMS", gamePid)
    if debug:
        checker.Expect("manager transport lost generation=1" in native, "Native observed Binder death")
        checker.Expect(any("manager connected generation=2 package=TXMS.Fixture.Manager signers=1 verdict=trusted"
                           in m for m in native), "reconnection re-verified the Manager")
        checker.Expect("handshake generation=2 reply=1" in native, "handshake repeated on generation 2")
        checker.Expect("bootstrap phase=manager-ready" in native, "manager-ready again after reconnect")
        checker.Expect(not any("bootstrap started" in m for m in native), "no second bootstrap")


def CheckTermination(log, arguments, checker, reason, extra):
    debug = arguments.mode != "production"
    gamePid = GamePid(log, checker)
    died = any(re.search(rf"Process TXMS\.Fixture\.Game \(pid {gamePid}\) has died", m)
               for m in log.Messages("ActivityManager"))
    checker.Expect(died, f"game process {gamePid} ended")
    checker.Expect(not log.Find("TXMS.FixtureManager", rf"handshake callerPid={gamePid} "),
                   "no handshake reached a Manager")
    if debug:
        native = log.Messages("TXMS", gamePid)
        checker.Expect(any(f"process terminating reason={reason}" in m for m in native),
                       f"Native terminated with reason={reason}")
        for pattern, description in extra:
            checker.Expect(any(re.search(pattern, m) for m in native), description)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True)
    parser.add_argument("--mode", required=True)
    parser.add_argument("--scenario", required=True,
                        choices=["happy", "reconnect", "manager-missing", "rogue-manager"])
    parser.add_argument("--identity", required=True, help="JSON with package, versionName, versionCode")
    parser.add_argument("--game-pid", type=int)
    arguments = parser.parse_args()

    log = DemoLog(arguments.log)
    identity = json.loads(arguments.identity)
    checker = Checker()
    if arguments.scenario == "happy":
        CheckHappy(log, arguments, checker, identity)
    elif arguments.scenario == "reconnect":
        CheckReconnect(log, arguments, checker, arguments.game_pid)
    elif arguments.scenario == "manager-missing":
        CheckTermination(log, arguments, checker, "bootstrap-deadline",
                         [(r"manager bind refused", "bindService refused while the Manager is missing")])
    else:
        CheckTermination(log, arguments, checker, "manager-untrusted",
                         [(r"verdict=certificate-mismatch", "Manager signed with a foreign key was rejected")])
    return 0 if checker.Report() else 1


if __name__ == "__main__":
    sys.exit(main())
