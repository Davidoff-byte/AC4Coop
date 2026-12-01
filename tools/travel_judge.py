"""S-travel judge (tools/scenarios/S-travel.ps1; pre-registered 2026-12-01 before the first run;
docs/v2/design/travel-together.md "Oracle").

usage: travel_judge.py <host log> <guest log>

The host's "[Travel] our fast travel to ..." lines, in order, are the phases: F (the world map, Havana -> sea), K (pilot,
sea -> Havana with the guest's follow off), B (pilot, Havana -> sea). Amendment 1 (before run 2): run 1 ran F, B (sea ->
Havana), K (Havana -> sea); K moved onto land because at sea the partner's Jackdaw leaves its fast-travel point on its own. Host time (us) in every line.
  X1  (F1, B1, K0) the host's travel was sent: "sent 1" on its line, or a "sent from the tick 1" line after it
  X2  (F, B) the guest logs the receipt and a "[Travel] go (follow)" within 65 s of it
  X3  (F, B) within N = 120 s of the host's travel, a guest "[Stats] travel" line with same=1 in the host's new world and
      0 <= dist <= M = 50 m, and the next two guest lines also same=1 with dist <= 50 m (held)
  K1  the guest logs "[Travel] notice: partner 0 is in another world <the host's new world>" after the K travel, and no
      "[Travel] go (follow)" between the K travel and its regroup go
  K2  the guest logs "[Travel] go (regroup)" after the K travel, and within N of it the X3 condition holds
Reported: the detour thread vs the tick thread, the entry's TargetWorld id vs the host's new world id (T-id), waits.
A phase with no host travel line is not judged (INVALID). Prints one line per phase and the check line last.
"""
import re
import sys

N_US, M = 120_000_000, 50.0

OUR = re.compile(r"\[Travel\] our fast travel to '([^']*)' ref ([0-9A-F]+) world ([0-9A-F]+) locked (\d+) vt ([0-9A-F]+) caller ([0-9A-F]+) "
                 r"\((\w+)\) thread (\d+) tick thread (\d) sent (\d) host (\d+) us")
TICKSENT = re.compile(r"\[Travel\] our fast travel to '([^']*)' sent from the tick (\d) host (\d+) us")
RX = re.compile(r"\[Travel\] peer \d+ fast-travels to '([^']*)' ref ([0-9A-F]+) world ([0-9A-F]+) \(seq (\d+), (\w+)\); follow mode (\d) host (\d+) us")
GO = re.compile(r"\[Travel\] go \(([\w ]+)\): to '([^']*)' ref ([0-9A-F]+) world ([0-9A-F]+) \((.*)\) host (\d+) us")
REF = re.compile(r"\[Travel\] go \(([\w ]+)\) refused: (.*) host (\d+) us")
WAIT = re.compile(r"\[Travel\] follow of peer \d+ (waits|expired): (.*) host (\d+) us")
WORLD = re.compile(r"\[Travel\] our world ([0-9A-F]+) \(was ([0-9A-F]+)\) host (\d+) us")
NOTICE = re.compile(r"\[Travel\] notice: partner (\d+) is in another world ([0-9A-F]+) .* host (\d+) us")
ICON = re.compile(r"\[Travel\] destination icon (on|removed).* host (\d+) us|\[Travel\] destination icon removed")
STATS = re.compile(r"\[Stats\] travel mode=(\d) world=([0-9A-F]+) peer=(-?\d+) peerWorld=([0-9A-F]+) same=(\d) self=\(([-\d.]+), ([-\d.]+), "
                   r"([-\d.]+)\) peerPos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\) dist=([-\d.]+) allowed=(\d+) .* host (\d+) us")


def read(path):
    d = dict(our=[], ticksent=[], rx=[], go=[], refused=[], wait=[], world=[], notice=[], stats=[], icon=0)
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            if m := OUR.search(line):
                g = m.groups()
                d['our'].append(dict(name=g[0], ref=g[1], world=g[2], caller=g[5], src=g[6], thread=int(g[7]), tickThread=g[8] == '1',
                                     sent=g[9] == '1', t=int(g[10])))
            elif m := TICKSENT.search(line):
                d['ticksent'].append(dict(name=m.group(1), ok=m.group(2) == '1', t=int(m.group(3))))
            elif m := RX.search(line):
                d['rx'].append(dict(name=m.group(1), world=m.group(3), t=int(m.group(7))))
            elif m := GO.search(line):
                d['go'].append(dict(why=m.group(1), name=m.group(2), world=m.group(4), how=m.group(5), t=int(m.group(6))))
            elif m := REF.search(line):
                d['refused'].append(dict(why=m.group(1), what=m.group(2), t=int(m.group(3))))
            elif m := WAIT.search(line):
                d['wait'].append(dict(kind=m.group(1), what=m.group(2), t=int(m.group(3))))
            elif m := WORLD.search(line):
                d['world'].append(dict(world=m.group(1), t=int(m.group(3))))
            elif m := NOTICE.search(line):
                d['notice'].append(dict(peer=int(m.group(1)), world=m.group(2), t=int(m.group(3))))
            elif m := STATS.search(line):
                g = m.groups()
                d['stats'].append(dict(world=g[1], peerWorld=g[3], same=g[4] == '1', dist=float(g[11]), allowed=int(g[12]), t=int(g[13])))
            elif 'destination icon on' in line:
                d['icon'] += 1
    return d


def arrived(stats, world, t0, t1):
    """First stats line in (t0, t1] with same=1 in `world` and 0 <= dist <= M, and the next two lines held."""
    for i, s in enumerate(stats):
        if not (t0 < s['t'] <= t1):
            continue
        if s['same'] and s['world'] == world and 0 <= s['dist'] <= M:
            nxt = stats[i + 1:i + 3]
            held = len(nxt) == 2 and all(n['same'] and n['world'] == world and 0 <= n['dist'] <= M for n in nxt)
            return s, held, nxt
    return None, False, []


def main():
    h, g = read(sys.argv[1]), read(sys.argv[2])
    for r in g['refused']:
        print(f"guest refusal ({r['why']}): {r['what']} at {r['t']}")
    for w in g['wait']:
        print(f"guest follow {w['kind']}: {w['what']} at {w['t']}")
    names = ['F', 'K', 'B']   # amendment 1 (before run 2): K before B, on land (run 1 ran F, B, K)
    res, invalid = {}, []
    for i, ph in enumerate(names):
        if i >= len(h['our']):
            invalid.append(ph)
            print(f'{ph}: no host travel line (not judged)')
            continue
        tr = h['our'][i]
        t0 = tr['t']
        t_next = h['our'][i + 1]['t'] if i + 1 < len(h['our']) else 1 << 62
        sent = tr['sent'] or any(s['ok'] and s['t'] >= t0 and s['name'] == tr['name'] and s['t'] < t_next for s in h['ticksent'])
        res[f'{ph}1' if ph != 'K' else 'K0'] = sent
        nw = next((w for w in h['world'] if w['t'] > t0), None)
        host_world = nw['world'] if nw else '?'
        print(f"{ph}: host travel '{tr['name']}' ({tr['src']}, caller {tr['caller']}) at {t0}: detour thread {tr['thread']} on the tick thread "
              f"{int(tr['tickThread'])}, sent {int(sent)}; entry world {tr['world']} host's new world {host_world} "
              f"(T-id {'equal' if tr['world'] == host_world else 'DIFFERENT'})")
        if ph in ('F', 'B'):
            rx = next((r for r in g['rx'] if r['t'] >= t0 - 1_000_000 and r['name'] == tr['name']), None)
            go = next((x for x in g['go'] if rx and x['why'] == 'follow' and rx['t'] <= x['t'] <= rx['t'] + 65_000_000), None)
            res[f'{ph}2'] = bool(rx and go)
            a, held, nxt = arrived(g['stats'], host_world, t0, t0 + N_US)
            res[f'{ph}3'] = bool(a and held)
            print(f"  guest: receipt {'+%.1f s' % ((rx['t'] - t0) / 1e6) if rx else 'none'}, follow go "
                  f"{'+%.1f s' % ((go['t'] - t0) / 1e6) if go else 'none'}, arrived "
                  f"{'+%.1f s at %.1f m' % ((a['t'] - t0) / 1e6, a['dist']) if a else 'no'}, held {int(held)} "
                  f"({', '.join('%.1f m' % n['dist'] for n in nxt)})")
        else:
            gok = next((x for x in g['go'] if x['why'] == 'regroup' and x['t'] > t0), None)
            notice = next((n for n in g['notice'] if n['t'] > t0 and n['world'] == host_world), None)
            follow_between = [x for x in g['go'] if x['why'] == 'follow' and t0 < x['t'] < (gok['t'] if gok else 1 << 62)]
            res['K1'] = bool(notice) and not follow_between
            a, held, nxt = arrived(g['stats'], host_world, gok['t'], gok['t'] + N_US) if gok else (None, False, [])
            res['K2'] = bool(gok and a and held)
            print(f"  guest: notice {'+%.1f s' % ((notice['t'] - t0) / 1e6) if notice else 'none'}, follows between {len(follow_between)}, "
                  f"regroup go {'+%.1f s' % ((gok['t'] - t0) / 1e6) if gok else 'none'}, arrived "
                  f"{'+%.1f s after the press at %.1f m' % ((a['t'] - gok['t']) / 1e6, a['dist']) if a else 'no'}, held {int(held)} "
                  f"({', '.join('%.1f m' % n['dist'] for n in nxt)})")
    print(f"guest destination icons: {g['icon']}; host follows: {sum(1 for x in h['go'] if x['why'] == 'follow')}")
    print(' '.join(f'{k}={v}' for k, v in res.items()) + (f" INVALID={','.join(invalid)}" if invalid else ''))


if __name__ == '__main__':
    main()
