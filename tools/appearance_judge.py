"""S-appearance judge (tools/scenarios/S-appearance.ps1; pre-registered 2026-12-01 before the first run).

usage: appearance_judge.py <guest log> <host log> <guest P line> <host P line>

Both logs are read up to the rig's phase P line (P is not measured). The guest's ghost of the host's Jackdaw (peer 0):
  Hs   the host's sent key sequence hash: "[Look] send ... hash Hs ... test 1" (the rotated sequence, Dev.PeerShipLookTest)
  Go   the guest's own selection hash: "[Look] self ver .. hash Go"
  D    Hs differs from Go and the host sent with test 1 (else the run cannot tell the partner's selection from our own:
       INVALID)
  CTRL every ghost read-back before the look turned on ("[Look] rebuild peer 0: built with 00000000") has sel 0 and a hash
       other than Hs; at least one such build (else INVALID: the detector's negative control did not run)
  A1   the first read-back after the look turned on: sel 1, hash Hs, ownMatch 0, logged within 30 s of a
       "[PeerShip] ghost of peer 0 built" line
  A2   the first read-back after the first "[Look] dev rebuild peer 0" (Dev.PeerShipLookRebuildSec): the same
  ALL  every read-back after the look turned on: sel 1 and hash Hs
  Amendment 3 (2026-12-06, after run 3, before run 4): D uses the last send (test 1 on every send, hash != Go, logged
       before the look turned on); the one-distinct-hash clause is dropped.
  Amendment 2 (2026-12-06, before run 2): A1, A2 and ALL also accept a read-back with match 1, partner hash Hs and n =
       partner n + 1 (the engine's slot 33 may append one key before the read point); which form held is printed.
  R    no "[Look] selector ... refused" on the guest; every "[Look] self" line on both copies has bad 0
Reported, not judged: the host's ghost of the guest's Jackdaw (the mirror direction), the keys' counts.
"""
import re
import sys

T = r'^\s*([\d.]+)\s'
SELF = re.compile(T + r'.*\[Look\] self ver (\d+) n (-?\d+) hash ([0-9A-F]{8}) bad (\d+)')
SEND = re.compile(T + r'.*\[Look\] send ver (\d+) n (\d+) hash ([0-9A-F]{8}) \(own hash ([0-9A-F]{8})\) test (\d)')
RB = re.compile(T + r'.*\[Look\] ghost readback peer (\d+) seq (\d+) ent \S+ n (-?\d+) hash ([0-9A-F]{8}) sel (\d) setHash ([0-9A-F]{8}) '
                r'partner ([0-9A-F]{8}) \(n (-?\d+)\) own ([0-9A-F]{8}) match (\d) ownMatch (\d)')
ON = re.compile(T + r'.*\[Look\] rebuild peer (\d+): built with ([0-9A-F]{8}), partner ([0-9A-F]{8})')
DEV = re.compile(T + r'.*\[Look\] dev rebuild peer (\d+)')
BUILT = re.compile(T + r'.*\[PeerShip\] ghost of peer (\d+) built')
REFUSED = re.compile(T + r'.*\[Look\] selector for peer (\d+) refused')


def read(path, last):
    ev = {'self': [], 'send': [], 'rb': [], 'on': [], 'dev': [], 'built': [], 'refused': []}
    with open(path, encoding='utf-8', errors='replace') as f:
        for i, line in enumerate(f, 1):
            if i > last:
                break
            for k, rx in (('self', SELF), ('send', SEND), ('rb', RB), ('on', ON), ('dev', DEV), ('built', BUILT), ('refused', REFUSED)):
                m = rx.search(line)
                if m:
                    ev[k].append(m.groups())
                    break
    return ev


def judge(me, other, peer, label):
    """me: the copy holding the ghost; other: the copy that owns the Jackdaw (its sent hash). Returns a dict."""
    r = {}
    sent = [s for s in other['send']]
    hs = sent[-1][3] if sent else None
    test = bool(sent) and all(s[5] == '1' for s in sent)
    own = me['self'][-1][3] if me['self'] else None
    # amendment 3 (2026-12-06, after run 3, before run 4): a copy sends several versions while it boots (run 3: n 0, 18,
    # 17); D judges the last send, which must precede the look turning on. The one-distinct-hash clause is dropped.
    t_on0 = next((float(x[0]) for x in me['on'] if int(x[1]) == peer and x[2] == '00000000'), None)
    before_on = bool(sent) and t_on0 is not None and float(sent[-1][0]) < t_on0
    r['D'] = bool(hs) and bool(own) and hs != own and test and before_on
    rb = [x for x in me['rb'] if int(x[1]) == peer]
    on = [x for x in me['on'] if int(x[1]) == peer and x[2] == '00000000']
    t_on = float(on[0][0]) if on else None
    pre = [x for x in rb if t_on is None or float(x[0]) < t_on]
    post = [x for x in rb if t_on is not None and float(x[0]) >= t_on]
    built = [float(x[0]) for x in me['built'] if int(x[1]) == peer]

    def ok(x):
        # amendment 2 (2026-12-06, before run 2): the read-back moved to the entry of the params build (sub_46D8E0, spawnlib
        # DetBuildParams), after the build's slot 33 (sub_5FD690 -> sub_79DD50) may append one key of the engine's own; a
        # read-back with every partner key in order plus at most one extra (the mod's "match 1" with n = partner n + 1) also
        # counts. The exact form (hash Hs) is still reported per read-back.
        sub = x[10] == '1' and x[7] == hs and int(x[3]) == int(x[8]) + 1
        return x[5] == '1' and (x[4] == hs or sub) and x[11] == '0'

    def near_build(x):
        t = float(x[0])
        return any(abs(t - b) <= 30.0 for b in built)
    r['CTRL'] = (all(x[5] == '0' and x[4] != hs for x in pre) if pre else 'NA')
    r['A1'] = bool(post) and ok(post[0]) and near_build(post[0])
    dev = [float(x[0]) for x in me['dev'] if int(x[1]) == peer]
    after_dev = [x for x in rb if dev and float(x[0]) > dev[0]]
    r['A2'] = bool(after_dev) and ok(after_dev[0]) and near_build(after_dev[0])
    r['ALL'] = bool(post) and all(x[5] == '1' and (x[4] == hs or (x[10] == '1' and x[7] == hs and int(x[3]) == int(x[8]) + 1)) for x in post)
    print(f'{label}: sent hash {hs} (sent lines {len(sent)}, distinct {len({s[3] for s in sent})}, test {test}, n {sent[-1][2] if sent else "?"}) '
          f'own hash {own}; look on at {t_on}; read-backs {len(rb)} (before {len(pre)}, after {len(post)}); dev rebuilds {len(dev)}; '
          f'builds {len(built)}')
    for x in rb:
        print(f'  read-back t {x[0]} seq {x[2]} n {x[3]} hash {x[4]} sel {x[5]} match {x[10]} ownMatch {x[11]} form {"exact" if x[4] == hs else "sub" if x[10] == "1" else "-"}'
              f'{" (before look)" if t_on is None or float(x[0]) < t_on else ""}')
    return r


def main():
    gl, hl, gp, hp = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    g = read(gl, gp); h = read(hl, hp)
    r = judge(g, h, 0, 'guest ghost of the host')
    m = judge(h, g, 1, 'host ghost of the guest (reported)')
    r['R'] = not g['refused'] and all(x[4] == '0' for x in g['self'] + h['self']) and bool(g['self']) and bool(h['self'])
    print(f'mirror (host ghost of the guest, not judged): ' + ' '.join(f'H{k}={v}' for k, v in m.items()))
    print(' '.join(f'{k}={v}' for k, v in r.items()))


if __name__ == '__main__':
    main()
