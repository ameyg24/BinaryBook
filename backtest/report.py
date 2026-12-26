"""Render a study or one --trace directory as offline HTML and standalone SVG."""
import argparse
import csv
from html import escape
from pathlib import Path

INK, SLATE, RULE = "#132e42", "#486276", "#dce5e7"
TEAL, ORANGE = "#007b73", "#bb5024"


def read(path):
    with path.open() as stream:
        return list(csv.DictReader(stream))


def number(x):
    places = 4 if 0 < abs(x) < 0.1 else 2
    return f"{x:,.{places}f}".rstrip("0").rstrip(".")


class Chart:
    def __init__(self, label, heading, description, footer):
        self.svg = ['<svg viewBox="0 0 1160 800" width="1160" height="800" '
                    'xmlns="http://www.w3.org/2000/svg" role="img">',
                    f'<title>{escape(heading)}</title><desc>{escape(description)}</desc>',
                    '<rect width="1160" height="800" fill="#f2f6f6"/>',
                    '<g font-family="Arial, Helvetica, sans-serif">']
        self.text(36, 40, "BINARYBOOK   /   " + label, TEAL, 14, bold=True)
        self.text(36, 88, heading, INK, 35, bold=True)
        self.text(37, 121, description, SLATE, 17)
        self.text(36, 774, footer, SLATE, 15)

    def text(self, x, y, text, color=INK, size=14, anchor="start", bold=False):
        self.svg.append(f'<text x="{x}" y="{y}" fill="{color}" font-size="{size}" '
                        f'font-weight="{700 if bold else 400}" text-anchor="{anchor}">'
                        f'{escape(text)}</text>')

    def legend(self, entries):
        x = 825
        for i, (name, color) in enumerate(entries):
            self.svg.append(f'<rect x="{x}" y="29" width="13" height="13" '
                            f'rx="{6 if not i else 1}" fill="{color}"/>')
            self.text(x + 21, 41, name, color, 15, bold=True)
            x += 116

    def panel(self, index, title, unit, series, ticks):
        left, top = 35 + 554 * (index % 2), 151 + 301 * (index // 2)
        self.svg.append(f'<rect x="{left}" y="{top}" width="536" height="283" rx="12" fill="white"/>')
        self.text(left + 20, top + 32, title, INK, 19, bold=True)
        self.text(left + 514, top + 31, unit, SLATE, 14, "end")
        ys = [v for _, _, points in series for _, v in points if v is not None]
        if not ys:
            self.text(left + 20, top + 150, "No eligible observations", SLATE)
            return
        low, high = min(0, min(ys)), max(0, max(ys))
        if low == high:
            high = low + 1
        x = lambda u: left + 100 + 402 * u
        y = lambda v: top + 233 - 169 * (v - low) / (high - low)
        for i in range(5):
            v = low + (high - low) * i / 4
            self.svg.append(f'<path d="M{x(0)} {y(v):.1f}H{x(1)}" stroke="{RULE}"/>')
            self.text(left + 87, round(y(v))+5, number(v), SLATE, 14, "end")
        if low < 0 < high:
            self.svg.append(f'<path d="M{x(0)} {y(0):.1f}H{x(1)}" stroke="{SLATE}" stroke-dasharray="4 4"/>')
        for u, tick in ticks:
            self.text(round(x(u)), top + 260, tick, SLATE, 14, "middle")
        for name, color, points in series:
            coords, start = [], True
            for u, v in points:
                if v is None:
                    start = True
                    continue
                coords.append(f'{"M" if start else "L"}{x(u):.1f},{y(v):.1f}')
                start = False
            self.svg.append(f'<path d="{" ".join(coords)}" fill="none" stroke="{color}" '
                            'stroke-linejoin="round" stroke-width="2.4"/>')
            if len(points) <= 16:
                for u, v in points:
                    if v is None:
                        continue
                    tag = "circle" if color == TEAL else "rect"
                    shape = (f'cx="{x(u):.1f}" cy="{y(v):.1f}" r="5.5"' if tag == "circle"
                             else f'x="{x(u)-4:.1f}" y="{y(v)-4:.1f}" width="8" height="8"')
                    self.svg.append(f'<{tag} {shape} fill="{color}" stroke="white" stroke-width="1">'
                                    f'<title>{escape(name)} · {number(v)}</title></{tag}>')

    def render(self):
        return "\n".join(self.svg + ["</g></svg>\n"])


def sensitivity(rows, name, events):
    chart = Chart("DELAY STUDY", name,
                  f"Median across five seeds   /   {events:,} events per run   /   50-share limit   /   $0.0003 per share",
                  "Order delay in microseconds, equally spaced categories. Synthetic prices and fills. No forced liquidation.")
    chart.legend([("Join", TEAL), ("Inventory skew", ORANGE)])
    join = [r for r in rows if r["strategy"] == "join"]
    skew = [r for r in rows if r["strategy"] == "skew"]
    ticks = [(i/(len(join)-1), row["delay_us"]) for i, row in enumerate(join)]
    metrics = [("equity_micro", "Net P&L", "USD", 1e6),
               ("max_drawdown_micro", "Maximum drawdown", "USD", 1e6),
               ("fill_pct", "Filled / posted shares", "%", 1),
               ("markout_1ms_micro", "1 ms markout", "cents / share", 1e4)]
    for i, (key, title, unit, scale) in enumerate(metrics):
        def series(group):
            return [(u, float(r[key])/scale if r[key] else None) for (u, _), r in zip(ticks, group)]
        chart.panel(i, title, unit, [("Join", TEAL, series(join)),
                                     ("Skew", ORANGE, series(skew))], ticks)
    return chart.render()


def path_chart(rows, name, description):
    chart = Chart("REPLAY PATH", name, description,
                  "Horizontal axis shows input sequence. Sampled paths are for inspection. Risk statistics use every update.")
    metrics = [("equity_micro", "Net P&L", "USD", 1e6, TEAL),
               ("position", "Inventory", "shares", 1, INK),
               ("drawdown_micro", "Drawdown", "USD", 1e6, ORANGE)]
    width = int(rows[-1]["sequence"])
    ticks = [(i/4, f"{round(i*width/4):,}") for i in range(5)]
    for i, (key, title, unit, scale, color) in enumerate(metrics):
        points = [(int(r["sequence"])/width, int(r[key])/scale) for r in rows]
        chart.panel(i, title, unit, [(title, color, points)], ticks)
    final = rows[-1]
    chart.svg.append(f'<rect x="589" y="452" width="536" height="283" rx="12" fill="{INK}"/>')
    chart.text(613, 490, "AT THE LAST UPDATE", "#9fd7cf", 14, bold=True)
    net = int(final["equity_micro"]) / 1e6
    chart.text(613, 559, f'{"−" if net < 0 else ""}${abs(net):,.4f}', "white", 38, bold=True)
    chart.text(613, 588, "Net P&L including the open position", "white", 16)
    chart.text(613, 662, f'Inventory    {int(final["position"]):,} shares', "white", 22, bold=True)
    chart.text(613, 695, f'{width:,} events', "#9fd7cf", 16)
    return chart.render()


def comparison(rows, trials, scenario):
    """Show the paired observations alongside the medians, including ties."""
    by_key = {(r["strategy"], r["delay_us"]): r for r in rows if r["scenario"] == scenario}
    grouped = {(r["strategy"], r["delay_us"], r["tape_seed"]): r
               for r in trials if r["scenario"] == scenario}
    seeds = {seed for _, _, seed in grouped}
    text = ("Orders cluster around a fixed price. This favors passive quoting."
            if scenario == "stationary" else
            "After a sweep the midpoint usually moves against the filled quote. "
            "Long delays can change which orders execute and even reverse the result.")
    parts = [f"<p>{text} External traders never react to the simulated strategy. "
             "All P&amp;L is simulated and includes fees.</p>",
             "<div class='scroll'><table><caption>Five paired tapes per delay. "
             "Dollar figures are medians across tapes.</caption><thead><tr>",
             "<th>Delay (μs)</th><th>Join P&amp;L</th><th>Skew P&amp;L</th>"
             "<th>Join drawdown</th><th>Skew drawdown</th>"
             "<th>Lower drawdown with skew</th></tr></thead><tbody>"]
    for delay in sorted({d for _, d in by_key}, key=int):
        better = sum(int(grouped["skew", delay, seed]["max_drawdown_micro"]) <
                     int(grouped["join", delay, seed]["max_drawdown_micro"]) for seed in seeds)
        parts.append(f'<tr><th scope="row">{int(delay):,}</th>')
        for key in ("equity_micro", "max_drawdown_micro"):
            for strategy in ("join", "skew"):
                x = float(by_key[strategy, delay][key]) / 1e6
                parts.append(f'<td>{"−" if x < 0 else ""}${abs(x):,.2f}</td>')
        parts.append(f"<td>{better} of {len(seeds)} tapes</td></tr>")
    parts.append("</tbody></table></div><p>Join quotes the best bid and ask. "
                 "Skew moves the quote that would add to inventory one cent away. "
                 "Markout measures the signed change from the fill price to the reference "
                 "midpoint one millisecond later, before fees.</p>")
    return "".join(parts)


def render(directory):
    panels, medians, trials = [], [], []
    if (directory / "trials.csv").exists():
        trials = read(directory / "trials.csv")
        medians = read(directory / "medians.csv")
        paths = read(directory / "paths.csv")
        for scenario in ("stationary", "adverse"):
            title = "Stationary flow" if scenario == "stationary" else "Adverse selection"
            rows = [r for r in medians if r["scenario"] == scenario]
            panels.append((title, scenario, sensitivity(rows, title, int(trials[0]["events"]))))
        for scenario in ("stationary", "adverse"):
            name = scenario.capitalize() + " path"
            panels.append((name, scenario + "-path", path_chart(
                [r for r in paths if r["scenario"] == scenario], name,
                "Synthetic tape   /   Seed 42   /   Join strategy   /   100 μs order delay")))
    else:
        row = read(directory / "summary.csv")[0]
        n = int(row["events"])
        with (directory / "equity.csv").open() as source:
            data = [r for r in csv.DictReader(source)
                    if int(r["sequence"]) in (1, n) or int(r["sequence"]) % max(1, n//800) == 0]
        details = (f'{row["source"].upper()} simulation   /   {row["strategy"]}   /   '
                   f'{row["delay_us"]} μs order delay   /   {row["fills"]} fills   /   '
                   f'Maximum drawdown ${int(row["max_drawdown_micro"])/1e6:,.4f}')
        panels.append(("Replay", "replay", path_chart(data, "Market maker", details)))
    tabs, views = [], []
    for i, (title, filename, svg) in enumerate(panels):
        (directory / (filename + ".svg")).write_text(svg, encoding="utf-8")
        tabs.append(f'<button aria-pressed="{str(i == 0).lower()}">{title}</button>')
        extra = comparison(medians, trials, filename) if filename in ("stationary", "adverse") else ""
        views.append(f'<section {"" if i == 0 else "hidden"}><div class="figure">{svg}</div>{extra}</section>')
    html = """<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>BinaryBook | Backtest report</title>
<style>
body{background:#f2f6f6;margin:0 auto;max-width:1160px;font-family:Arial,sans-serif}
section{padding-bottom:24px;color:#132e42}
.figure{overflow-x:auto}@media(max-width:720px){svg{min-width:720px}}
p,.scroll{margin:0 3% 18px;line-height:1.55}.scroll{overflow-x:auto}
table{width:100%;border-collapse:collapse;background:white;font-variant-numeric:tabular-nums}
caption{text-align:left;color:#486276;padding-bottom:9px;font-weight:600}
td,th{text-align:right;padding:10px 12px;border-bottom:1px solid #dce5e7;white-space:nowrap;font-size:14px}
thead{background:#132e42;color:white}tbody tr:hover{background:#ddf2ee}
nav{display:flex;flex-wrap:wrap;gap:8px;margin:22px 3% 0}svg{max-width:100%;height:auto}
button{cursor:pointer;font:600 14px Arial;border:1px solid #bacbce;background:white;
color:#132e42;padding:10px 16px;border-radius:24px}
button[aria-pressed=true]{background:#132e42;color:white;border-color:#132e42}
</style><nav>""" + "".join(tabs) + "</nav>" + "".join(views) + """
<script>
const buttons = document.querySelectorAll("button");
buttons.forEach((btn,i)=>btn.onclick=()=>{
  document.querySelectorAll("section").forEach((el,j)=>el.hidden=i!==j);
  buttons.forEach((b,j)=>b.setAttribute("aria-pressed",String(i===j)));
});
</script></html>"""
    (directory / "report.html").write_text(html, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    render(parser.parse_args().directory)
