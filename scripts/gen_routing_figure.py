#!/usr/bin/env python3
"""Build docs/img/routing.svg: one packet's way through the mesh, animated (SMIL, no script),
with a popup at each routing decision. Called by gen_readme_figures.py, or by itself:

    python3 scripts/gen_routing_figure.py [out.svg]

All animations share one duration (D) and start together, so they stay in step. To look at
one moment, open the file in a browser and run in its console:
    s = document.querySelector('svg'); s.pauseAnimations(); s.setCurrentTime(22)
"""
import os, sys
D = 55.0
W, H = 860, 524
N = {'PA': (46, 250), 'A': (140, 250), 'R1': (300, 170), 'R2': (500, 170), 'R3': (300, 340),
     'R4': (470, 340), 'R5': (628, 352), 'B': (720, 250), 'PB': (814, 250)}
def kt(pairs):          # [(t, v)] -> keyTimes, values (adds 0 and D ends)
    if pairs[0][0] > 0: pairs = [(0, pairs[0][1])] + pairs
    if pairs[-1][0] < D: pairs = pairs + [(D, pairs[-1][1])]
    return ';'.join(f'{t / D:.4f}'.rstrip('0').rstrip('.') if t not in (0, D) else ('0' if t == 0 else '1') for t, _ in pairs), ';'.join(str(v) for _, v in pairs)
def fade(a, b, f=0.4, top=1):   # visible from a to b
    return anim('opacity', [(a, 0), (a + f, top), (b - f, top), (b, 0)])
def anim(attr, pairs):
    k, v = kt(pairs)
    return f'<animate attributeName="{attr}" dur="{D:g}s" repeatCount="indefinite" keyTimes="{k}" values="{v}"/>'
o = []
o.append(f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" role="img" aria-labelledby="t d">
<title id="t">How a packet finds its way</title>
<desc id="d">Animation. A packet travels from a phone through a companion node, five repeaters and a second companion node to another phone. Popups explain each decision: the companion picks the route with the lowest cost and keeps a spare; a repeater whose neighbour stops acknowledging switches to its spare route; a repeater at a hop that works one way only sends the frame blind; a repeater that hears it and has a confirmed route carries it on. The delivery receipt from the receiving phone then travels back by a different path: over the link that stopped acknowledging, used blind in the direction that still works.</desc>
<style>
  .bg{{fill:#ffffff}} .t{{fill:#191919}} .s{{fill:#666666}}
  .lk{{stroke:#c2c2c2;stroke-width:2}} .ow{{stroke:#c2c2c2;stroke-width:2;stroke-dasharray:5 5}} .bt{{stroke:#257de0;stroke-width:2;stroke-dasharray:3 4}}
  .node{{fill:#f9f9f9;stroke:#8a8a8a;stroke-width:2}} .comp{{fill:#f9f9f9;stroke:#257de0;stroke-width:3}} .dev{{fill:none;stroke:#257de0;stroke-width:2}}
  .pk{{fill:#f47230;stroke:#ffffff;stroke-width:2}} .ring{{fill:none;stroke:#f47230;stroke-width:2}} .bad{{stroke:#d1242f;stroke-width:3;stroke-linecap:round}}
  .used{{stroke:#f47230;stroke-width:4;stroke-linecap:round}} .used2{{stroke:#00a37f;stroke-width:4;stroke-linecap:round}} .ak{{fill:#00a37f;stroke:#ffffff;stroke-width:2}} .ring2{{fill:none;stroke:#00a37f;stroke-width:2}} .pop2{{fill:#ffffff;stroke:#00a37f;stroke-width:1.5}} .ptr2{{stroke:#00a37f;stroke-width:1.5}} .pop{{fill:#ffffff;stroke:#f47230;stroke-width:1.5}} .ptr{{stroke:#f47230;stroke-width:1.5}}
  text{{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Helvetica,Arial,sans-serif;font-size:13px}} .h{{font-size:16px;font-weight:600}} .sm{{font-size:12px}} .b{{font-weight:600}}
  @media (prefers-color-scheme: dark) {{
    .bg{{fill:#191919}} .t{{fill:#efefef}} .s{{fill:#9c9c9c}}
    .lk{{stroke:#474747}} .ow{{stroke:#474747}} .bt{{stroke:#338ced}}
    .node{{fill:#232323;stroke:#7a7a7a}} .comp{{fill:#232323;stroke:#338ced}} .dev{{stroke:#338ced}}
    .pk{{fill:#f47230;stroke:#191919}} .ak{{stroke:#191919}} .pop{{fill:#232323}} .pop2{{fill:#232323}} .bad{{stroke:#f85149}}
  }}
</style>
<rect class="bg" width="{W}" height="{H}" rx="8"/>
<text x="24" y="34" class="t h">How a packet finds its way</text>
<text x="24" y="54" class="s sm">One message from phone to phone, and its delivery receipt back. The loop takes {D:g} seconds; nodes and costs are illustrative.</text>''')
# links
def line(a, b, cls, extra=''):
    (x1, y1), (x2, y2) = N[a], N[b]
    return f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" class="{cls}"{extra}/>'
for a, b in [('A', 'R1'), ('A', 'R3'), ('R1', 'R2'), ('R1', 'R3'), ('R2', 'B'), ('R3', 'R4'), ('R5', 'B'), ('R2', 'R5')]:
    o.append(line(a, b, 'lk'))
for a, b in [('R4', 'B'), ('R4', 'R5')]:
    o.append(line(a, b, 'ow'))
o.append(line('PA', 'A', 'bt')); o.append(line('PB', 'B', 'bt'))
# the path taken lights up behind the packet
T = dict(start=0.3, atA=1.6, leaveA=7.6, atR1=9.0, tryend=10.2, back=11.0, leaveR1=17.2, atR3=18.6, atR4=20.0,
         ring=23.2, atR5=25.4, leaveR5=31.6, atB=33.0, atPB=34.2, end=38.0,
         ack=38.6, ackB=39.8, ackR2=41.3, ring2=44.4, ackR1=46.4, leaveR1b=47.6, ackA=49.0, ackPA=50.2, END=54.4)
def used(a, b, t0, t1, cls='used'):
    (x1, y1), (x2, y2) = N[a], N[b]
    L = ((x2 - x1) ** 2 + (y2 - y1) ** 2) ** 0.5
    return (f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" class="{cls}" stroke-dasharray="{L:.1f}" stroke-dashoffset="{L:.1f}" opacity="0.45">'
            + anim('stroke-dashoffset', [(t0, f'{L:.1f}'), (t1, 0), (T['END'], 0), (T['END'] + 0.3, f'{L:.1f}')]) + '</line>')
o.append(used('PA', 'A', T['start'], T['atA'])); o.append(used('A', 'R1', T['leaveA'], T['atR1']))
o.append(used('R1', 'R3', T['leaveR1'], T['atR3'])); o.append(used('R3', 'R4', T['atR3'], T['atR4']))
o.append(used('R5', 'B', T['leaveR5'], T['atB'])); o.append(used('B', 'PB', T['atB'], T['atPB']))
# the receipt's way back, beside the outward trace where they share a hop
def shifted(a, b, dy):
    N[a + "'"] = (N[a][0], N[a][1] + dy); N[b + "'"] = (N[b][0], N[b][1] + dy); return a + "'", b + "'"
o.append(used(*shifted('PB', 'B', 6), T['ack'], T['ackB'], 'used2')); o.append(used('B', 'R2', T['ackB'], T['ackR2'], 'used2'))
o.append(used('R1', 'A', T['leaveR1b'], T['ackA'], 'used2').replace('<line ', '<line transform="translate(4,7)" '))
o.append(used(*shifted('A', 'PA', 6), T['ackA'], T['ackPA'], 'used2'))
# the link that stops answering
mx, my = (N['R1'][0] + N['R2'][0]) / 2 + 10, N['R1'][1]
o.append(f'<g opacity="0"><line x1="{mx-8}" y1="{my-8}" x2="{mx+8}" y2="{my+8}" class="bad"/><line x1="{mx-8}" y1="{my+8}" x2="{mx+8}" y2="{my-8}" class="bad"/>'
         + anim('opacity', [(T['tryend'] - 0.1, 0), (T['tryend'] + 0.3, 1), (T['END'], 1), (T['END'] + 0.3, 0)]) + '</g>')
# blind frame: rings from R4
for dt in (0, 0.7):
    t0 = T['ring'] + dt
    o.append(f'<circle cx="{N["R4"][0]}" cy="{N["R4"][1]}" r="20" class="ring" opacity="0">'
             + anim('r', [(t0, 20), (t0 + 1.8, 170)]) + anim('opacity', [(t0 - 0.01, 0), (t0, 0.9), (t0 + 1.8, 0)]) + '</circle>')
for dt in (0, 0.7):
    t0 = T['ring2'] + dt
    o.append(f'<circle cx="{N["R2"][0]}" cy="{N["R2"][1]}" r="20" class="ring2" opacity="0">'
             + anim('r', [(t0, 20), (t0 + 1.8, 212)]) + anim('opacity', [(t0 - 0.01, 0), (t0, 0.9), (t0 + 1.8, 0)]) + '</circle>')
# nodes
for n, (x, y) in [kv for kv in N.items() if not kv[0].endswith("'")]:
    if n in ('PA', 'PB'):
        o.append(f'<rect x="{x-11}" y="{y-19}" width="22" height="38" rx="4" class="dev"/><line x1="{x-4}" y1="{y+13}" x2="{x+4}" y2="{y+13}" class="dev"/>')
        o.append(f'<text x="{x}" y="{y+38}" class="s sm" text-anchor="middle">phone</text>')
    else:
        o.append(f'<circle cx="{x}" cy="{y}" r="20" class="{"comp" if n in "AB" else "node"}"/><text x="{x}" y="{y+5}" class="t b" text-anchor="middle">{n}</text>')
o.append(f'<text x="{N["A"][0]}" y="{N["A"][1]+40}" class="s sm" text-anchor="middle">companion</text>')
o.append(f'<text x="{N["B"][0]}" y="{N["B"][1]+40}" class="s sm" text-anchor="middle">companion</text>')
o.append(f'<text x="{(N["PA"][0]+N["A"][0])/2}" y="{N["A"][1]-30}" class="s sm" text-anchor="middle">Bluetooth</text>')
o.append(f'<text x="{(N["PB"][0]+N["B"][0])/2}" y="{N["B"][1]-30}" class="s sm" text-anchor="middle">Bluetooth</text>')
# the packet
tryx = N['R1'][0] + 0.55 * (N['R2'][0] - N['R1'][0])
pts = [('PA', 0), ('PA', T['start']), ('A', T['atA']), ('A', T['leaveA']), ('R1', T['atR1']), ((tryx, N['R1'][1]), T['tryend']),
       ('R1', T['tryend'] + 0.01), ('R1', T['leaveR1']), ('R3', T['atR3']), ('R4', T['atR4']), ('R4', T['ring'] + 1.0),
       ('R5', T['ring'] + 1.01), ('R5', T['leaveR5']), ('B', T['atB']), ('PB', T['atPB']), ('PB', D)]
xy = [N[p] if isinstance(p, str) else p for p, _ in pts]
kx, vx = kt([(t, f'{x:g}') for (x, _), (_, t) in zip(xy, pts)]); ky, vy = kt([(t, f'{y:g}') for (_, y), (_, t) in zip(xy, pts)])
o.append(f'<circle r="8" class="pk" cx="{N["PA"][0]}" cy="{N["PA"][1]}" opacity="0">'
         f'<animate attributeName="cx" dur="{D:g}s" repeatCount="indefinite" keyTimes="{kx}" values="{vx}"/>'
         f'<animate attributeName="cy" dur="{D:g}s" repeatCount="indefinite" keyTimes="{ky}" values="{vy}"/>'
         + anim('opacity', [(0, 0), (T['start'], 1), (T['tryend'] - 0.5, 1), (T['tryend'], 0), (T['back'] - 0.3, 0), (T['back'], 1),
                            (T['ring'], 1), (T['ring'] + 0.6, 0), (T['atR5'] - 0.4, 0), (T['atR5'], 1), (T['end'] - 0.4, 1), (T['end'], 0)]) + '</circle>')
pts = [('PB', 0), ('PB', T['ack']), ('B', T['ackB']), ('R2', T['ackR2']), ('R2', T['ring2'] + 1.0), ('R1', T['ring2'] + 1.01),
       ('R1', T['leaveR1b']), ('A', T['ackA']), ('PA', T['ackPA']), ('PA', D)]
kx, vx = kt([(t, f'{N[p][0]:g}') for p, t in pts]); ky, vy = kt([(t, f'{N[p][1]:g}') for p, t in pts])
o.append(f'<circle r="8" class="ak" cx="{N["PB"][0]}" cy="{N["PB"][1]}" opacity="0">'
         f'<animate attributeName="cx" dur="{D:g}s" repeatCount="indefinite" keyTimes="{kx}" values="{vx}"/>'
         f'<animate attributeName="cy" dur="{D:g}s" repeatCount="indefinite" keyTimes="{ky}" values="{vy}"/>'
         + anim('opacity', [(T['ack'] - 0.4, 0), (T['ack'], 1), (T['ring2'], 1), (T['ring2'] + 0.6, 0), (T['ackR1'] - 0.4, 0), (T['ackR1'], 1),
                            (T['END'] - 0.4, 1), (T['END'], 0)]) + '</circle>')
# popups
def popup(node, x, y, w, head, lines, t0, t1, k=''):
    for l in lines: assert len(l) * 6.3 <= w - 24, (l, len(l))
    h = 30 + 17 * len(lines) + 6
    nx, ny = N[node]
    px = min(max(nx, x + 16), x + w - 16)
    py, ty = (y + h, ny - 21) if y + h < ny else (y, ny + 21)
    s = f'<g opacity="0">{fade(t0, t1)}<line x1="{px}" y1="{py}" x2="{nx}" y2="{ty}" class="ptr{k}"/><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="6" class="pop{k}"/>'
    s += f'<text x="{x+12}" y="{y+21}" class="t b">{head}</text>'
    for i, l in enumerate(lines): s += f'<text x="{x+12}" y="{y+40+17*i}" class="t sm">{l}</text>'
    return s + '</g>'
o.append(popup('A', 24, 68, 372, 'A picks the cheapest route, and keeps a spare', [
    'A hop costs 1 ÷ how well the next node hears us.',
    'A hop that is not confirmed costs 50.',
    'By R1: 3.2. By R3: 52. So it goes by R1.'], T['atA'], T['leaveA']))
o.append(popup('R1', 190, 68, 372, 'R1 switches to its spare route', [
    'R2 does not acknowledge the frame, try after try.',
    'R1 stops trusting that link and sends by R3 at once,',
    'without waiting for the next round of beacons.'], T['tryend'] + 0.2, T['leaveR1']))
o.append(popup('R4', 300, 402, 372, 'R4 sends the frame blind', [
    'B has never confirmed that it hears R4, so this hop',
    'cannot be acknowledged. The frame goes out to',
    'everyone in reach, with no answer expected.'], T['atR4'], T['atR5'] - 0.2))
o.append(popup('R5', 464, 402, 372, 'R5 carries it on', [
    'R5 heard the blind frame and has a confirmed route',
    'to B: from here every hop is acknowledged again.',
    'A node without a route would repeat it blind, once.'], T['atR5'], T['leaveR5']))
o.append(popup('B', 464, 68, 372, 'Delivered', [
    'B hands the message to its phone over Bluetooth.',
    'The phone answers with a delivery receipt, which',
    'Reticulum sends back to the sender.'], T['atB'], T['end']))
o.append(popup('R2', 464, 68, 372, 'The receipt takes its own way back', [
    'R2 no longer hears R1, but R1 still hears R2. So R2',
    'sends the receipt blind and R1 carries it on to A:',
    'the link is used in the direction that still works.'], T['ackR2'], T['leaveR1b'], '2'))
o.append(popup('A', 24, 68, 372, 'Confirmed', [
    'The sending phone shows the message as delivered.',
    'Out by R1, R3, R4 and R5; back by R2 and R1.'], T['ackA'], T['END'], '2'))
# legend
y = H - 14
o.append(f'<circle cx="32" cy="{y-4}" r="6" class="pk"/><text x="46" y="{y}" class="s sm">the message</text>')
o.append(f'<circle cx="142" cy="{y-4}" r="6" class="ak"/><text x="156" y="{y}" class="s sm">its receipt</text>')
o.append(f'<line x1="228" y1="{y-4}" x2="256" y2="{y-4}" class="lk"/><text x="264" y="{y}" class="s sm">works both ways</text>')
o.append(f'<line x1="376" y1="{y-4}" x2="404" y2="{y-4}" class="ow"/><text x="412" y="{y}" class="s sm">one way only</text>')
o.append(f'<circle cx="518" cy="{y-4}" r="7" class="ring"/><text x="533" y="{y}" class="s sm">blind frame</text>')
o.append(f'<line x1="630" y1="{y-10}" x2="642" y2="{y+2}" class="bad"/><line x1="630" y1="{y+2}" x2="642" y2="{y-10}" class="bad"/><text x="652" y="{y}" class="s sm">no acknowledgement</text>')
o.append('</svg>')
def write(path):
    with open(path, 'w') as f: f.write('\n'.join(o) + '\n')

if __name__ == '__main__':
    write(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'docs', 'img', 'routing.svg'))
