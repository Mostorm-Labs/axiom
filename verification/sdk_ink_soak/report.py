"""Validate the raw evidence and generate an offline, self-contained report."""
from collections import Counter, defaultdict
from html import escape
import json
from math import ceil
from statistics import median
from pathlib import Path
import sys

LABELS = {"windows": "Windows Ink · 桌面 SDK", "s65": "朗国 S65 · Surface",
          "fallback": "普通 Android 回退 · 未验证硬件加速"}
NAMES = dict(curve="连续曲线", circle="画圆", zigzag="快速折返", short="短笔与点按",
             style="切换颜色、粗细和透明度", switch="切换工具与开关", navigation="双指缩放后书写",
             concurrent="并发书写", history="撤销与重做", lifecycle="生命周期", continuous="连续书写")


def percentile(series, p=95):
    return sorted(series)[ceil(len(series) * p / 100) - 1] if series else None


def comparable_growth(samples, key):
    # Use like-for-like windows, skipping the first warm-up cycle. A changing
    # workload (reopen vs. writing) is not evidence of a leak.
    series = defaultdict(list)
    for sample in samples:
        if sample.get("phase") in ("curve", "continuous", "lifecycle") and isinstance(sample.get(key), int):
            series[sample["phase"], sample["t"] // 600000].append(sample[key])
    for phase in ("curve", "continuous", "lifecycle"):
        levels = [median(group) for (name, cycle), group in series.items()
                  if name == phase and cycle >= 1 and len(group) >= 6]
        if len(levels) >= 4 and all(b > a for a,b in zip(levels[-4:-1], levels[-3:])):
            return levels[-4], levels[-1]
    return None


def summarize(info, rows):
    failures = []
    warnings = []
    samples = []
    phases = defaultdict(Counter)
    actions, previews, lifecycle, statuses, inputs = (Counter() for _ in range(5))
    recoveries = []
    sdk_recoveries = {}
    status_reasons = Counter()
    status_events = 0
    timeline = []
    pixel_pair = []
    probe_count = 0
    width_checks = 0
    eligible = 0
    last_op = 0
    latency = defaultdict(list)
    phase_visits = Counter()
    commit, present, lines = [], [], []
    start = end = None
    count = strokes = waits = last = gap = 0
    mode = info["mode"]
    paper = info["profile"] == "background"
    paper_events = []
    expected_status = "unsupported" if mode == "fallback" else "ready"
    if info.get("failure"):
        failures.append(info["failure"])

    def require(ok, message):
        if not ok and message not in failures and len(failures) < 20:
            failures.append(message)

    for line_no, line in enumerate(rows, 1):
        try:
            row = json.loads(line)
            kind, t = row["kind"], row["t"]
            require(isinstance(t, int) and t >= last, "事件时间不连续")
            last = t
            require(end is None, "结束标记之后仍有事件")
            if paper:
                paper_events.append(row)
            if kind == "start":
                require(line_no == 1, "起始标记错误")
                start = row
                require(row["status"] == expected_status and row["mode"] == mode, "设备或加速状态不匹配")
                require(row["seconds"] == info["seconds"], "运行时长配置不一致")
                if "kit" in info:
                    require(row["sdk"] == info["kit"]["sdk"] and row["revision"] == info["kit"]["revision"],
                            "运行时 SDK 与测试包版本或提交不一致")
                if mode == "s65":
                    require(row.get("product") == "S65", "设备产品名与 S65 不匹配")
            elif kind == "phase":
                phase_visits[row["name"]] += 1
            elif kind == "width":
                require(mode == "windows" and row["index"] == count+1 and row["expectedWidth"] > 0
                        and abs(row["width"]-row["expectedWidth"]) <= 3, "Windows 预览宽度异常")
                width_checks += 1
            elif kind == "pixel":
                require(row["index"] == count+1 and row["released"] == bool(pixel_pair),
                        "预览抽样序号或抬笔顺序错误")
                require(abs(row["alpha"]-row["expectedAlpha"]) <= 3, "预览透明度偏差")
                target = row["expectedWidth"]
                require(abs(row["width"]-target) <= (3 if target else 0), "预览宽度偏差或残留")
                pixel_pair.append(row)
            elif kind == "op":
                action, n, preview = row["action"], row["strokes"], row["preview"]
                count += 1
                require(t - last_op <= 35000, "操作中断超过 35 秒")
                last_op = t
                require(row["index"] == count, "操作序号缺失或重复")
                expected_strokes = 0 if paper and action == "paperNavigation" else {"cancel": 0, "concurrent": 2}.get(action, 1)
                require(n == expected_strokes, "提交笔数不符")
                require(row["status"] == ("disabled" if action == "off" and mode != "fallback"
                                          else expected_status), "操作完成时加速状态异常")
                seen = action in ("line", "style") and mode != "fallback"
                test = action in ("line", "style", "off", "marker")
                require(preview == ("seen" if seen else "absent" if test else "unchecked"),
                        "预览像素与场景不符")
                if test and start and start.get("pixelPairs"):
                    if len(pixel_pair) != 2:
                        require(False, "缺少书写与抬笔的配对像素记录")
                    else:
                        wet, dry = pixel_pair
                        require((wet["expectedAlpha"] > 0) == seen and (wet["expectedWidth"] > 0) == seen
                                and dry["expectedAlpha"] == 0 and dry["expectedWidth"] == 0,
                                "像素抽样期望与场景不符")
                        if seen:
                            width_checks += 1
                    pixel_pair.clear()
                elif pixel_pair:
                    require(False, "意外的像素记录")
                if seen:
                    eligible += 1
                if test:
                    probe_count += 1
                if paper and action == "paperNavigation":
                    require(0 < row["gestureMs"] <= 3000 and len(row["updateMs"]) == 14
                            and all(value > 0 for value in row["updateMs"]), "导航耗时或更新采样异常")
                else:
                    require(0 <= row["commitMs"] <= row["presentMs"] <= 3000, "提交或呈现超时")
                if n:
                    commit.append(row["commitMs"])
                    present.append(row["presentMs"])
                    latency[t // max(10000, info["seconds"] * 1000 // 360)].append(row["presentMs"])
                if action == "line":
                    lines.append(row["presentMs"])
                strokes += n
                phases[row["phase"]].update(operations=1, strokes=n)
                actions[action] += 1
                previews[preview] += 1
                inputs[row.get("input", info["input"])] += 1
            elif kind == "sample":
                gap = max(gap, t - (samples[-1]["t"] if samples else 0))
                require(all(isinstance(row.get(key), int) and row[key] >= 0 for key in
                            ("memoryKB", "cpuMs", "threads", "handles")), "资源采样不完整")
                statuses[row["status"]] += 1
                samples.append(row)
            elif kind == "lifecycle":
                lifecycle[row["action"]] += 1
                require(row["status"] == expected_status, "生命周期恢复失败")
            elif kind == "inkStatus":
                epoch, status, reason, n = (row[k] for k in ("epoch","status","reason","recoveryCount"))
                require(start and start.get("previewEvents"), "未声明的加速通知")
                require(isinstance(epoch,int) and 1 <= epoch <= len(sdk_recoveries)+1, "会话编号无效")
                require(epoch >= max(sdk_recoveries, default=0), "过期会话发出了加速事件")
                require(isinstance(n,int) and n >= sdk_recoveries.get(epoch,0), "会话内恢复计数倒退")
                if mode == "fallback":
                    require(status=="unsupported" and reason=="deviceUnsupported" and n==0,
                            "设备不支持时回退原因或恢复计数不符")
                else:
                    expected_reason = ("presenterUnavailable" if mode=="windows" else "driverUnavailable")
                    require(status in ("ready","disabled","detached","starting","unavailable") and
                            reason == (expected_reason if status=="unavailable" else None),
                            "加速状态与原因不符")
                if reason or n > sdk_recoveries.get(epoch,0):
                    timeline.append(dict(t=t,phase=row["phase"],detail=f"session {epoch} / {status} / {reason} / {n}"))
                sdk_recoveries[epoch]=n
                status_reasons[reason or status]+=1
                status_events+=1
            elif kind == "waiting":
                waits += 1
                timeline.append({"t": t, "phase": row["phase"], "detail": row["status"]})
            elif kind == "recovery":
                recoveries.append(row["ms"])
                timeline.append({"t": t, "phase": row["phase"], "detail": f'恢复耗时 {row["ms"]} ms'})
                require(0 <= row["ms"] <= 2000, "加速恢复超时")
            elif kind == "finish":
                end = row
                require(row["operations"] == count, "结束计数不符")
                require(t >= info["seconds"] * 1000, "未达到目标时长")
            elif kind == "error":
                if mode != "fallback" and row.get("action") in ("line", "style"):
                    eligible += 1
                timeline.append({"t": t, "phase": row["phase"], "detail": row["message"]})
                require(False, row["message"])
            elif not (paper and kind in ("paper", "paperEnd", "display")):
                require(False, "未知事件类型")
        except (TypeError, KeyError, ValueError, UnicodeError) as e:
            failures.append(f"事件行 {line_no} 无效 / {e}")
            break

    require(start and end and count and strokes, "缺少起止记录或有效笔迹")
    require(len(samples) >= 2 and max(gap, last - samples[-1]["t"]) <= 20000, "资源采样中断")
    require(waits == len(recoveries), "存在未恢复的加速中断")
    if info["seconds"] >= 60:
        require(set(phases) == set(info["phases"]), "阶段覆盖不全")
    if info["profile"] == "mixed" and info["seconds"] >= 600:
        require(all(phase_visits[k] >= info["seconds"] // 600 for k in info["phases"]), "完整循环缺失")
    require(previews["absent" if mode == "fallback" else "seen"] > 0, "缺少预览像素证据")
    require(not pixel_pair, "预览抽样未完成")
    if mode == "windows":
        require(width_checks == actions["style"], "缺少 Windows 笔宽抽样")
    if info["seconds"] >= 300 and info["input"] == "both":
        require(inputs["pen"] and inputs["touch"], "Windows 触摸或笔输入缺失")
    cycles = ["background", "reopen", "reattach"]
    if start and start.get("pixelPairs"):
        cycles.append("recreate")
    if mode == "windows":
        cycles.append("annotation")
    for key in cycles:
        require(lifecycle[key] >= info.get("minCycles", 0), "生命周期次数不足 / " + key)
        require(lifecycle[key] == actions[key], "生命周期开始和完成数不符")
    if info["seconds"] >= 300 and info["profile"] not in ("continuous", "background"):
        require(all(lifecycle[k] for k in cycles), "生命周期场景覆盖不全")
    if info["seconds"] >= 300 and info["profile"] == "mixed":
        require(all(actions[k] for k in ("marker", "off", "cancel", "eraser", "concurrent",
                                         "navigation", "history", "line", "style", "tap")), "关键动作缺失")
    if start and start.get("previewEvents"):
        expected_epochs = 1 + actions["reopen"] + (2*actions["annotation"] if mode == "windows" else 0)
        require(len(sdk_recoveries)==expected_epochs, "部分会话缺少加速订阅")
    if sum(sdk_recoveries.values()):
        warnings.append(f"SDK 报告 {sum(sdk_recoveries.values())} 次成功恢复，包括两次采样之间的恢复")
    if waits:
        warnings.append(f"记录到 {waits} 次加速恢复，最长 {max(recoveries, default=0)} ms")
    comparison = {}
    if len(lines) >= 40:
        size = min(100, len(lines)//2)
        first, final = percentile(lines[:size]), percentile(lines[-size:])
        comparison = dict(window=size, first=first, last=final)
        if final > first * 1.2:
            warnings.append(f"同一直线场景呈现 P95 从 {first} 增至 {final} ms，请复核")
    resources = {}
    for key in ("memoryKB", "threads", "handles", "cpuMs", "graphicsKB", "dedicatedKB"):
        values = [r[key] for r in samples if isinstance(r.get(key), int)]
        if values:
            resources[key] = dict(first=values[0], peak=max(values), last=values[-1])
            if key != "cpuMs":
                increase = comparable_growth(samples, key)
                if increase:
                    warnings.append(f"相同负载下 {key} 中位数连续四轮增长，{increase[0]} → {increase[1]}")
    paper_stats = {}
    if paper:
        try:
            paper_stats = summarize_background(paper_events, info, require)
        except (KeyError, TypeError, ValueError):
            require(False, "背景对照记录不完整或格式无效")
    return dict(**paper_stats, sdkRecoveries=sum(sdk_recoveries.values()) if status_events else None,
                previewSessions=len(sdk_recoveries), previewEvents=status_events, previewReasons=status_reasons,
                timeline=timeline, pixelChecks=probe_count, widthChecks=width_checks,
                accelerationProbes=eligible, accelerationRate=previews["seen"]/eligible if eligible else None,
                 presentTrend=[percentile(v) for v in latency.values()],
                verdict="FAIL" if failures else "PASS", info=info, start=start or {}, elapsedMs=last,
                failures=failures, warnings=warnings, operations=count, strokes=strokes, phases=phases,
                actions=actions, inputs=inputs, previews=previews, lifecycle=lifecycle, recoveries=recoveries,
                sampleCount=len(samples), statuses=statuses, resources=resources, lineP95Ms=comparison,
                commitP95Ms=percentile(commit), presentP95Ms=percentile(present)), samples


def distribution(values):
    return dict(n=len(values), p50=percentile(values, 50), p95=percentile(values),
                max=max(values, default=None))


def summarize_background(rows, info, require):
    display = next((row for row in rows if row["kind"] == "display"), {})
    require(bool(display), "缺少显示器和画板尺寸记录")
    result = {}
    document_ids = set()
    for mode in info["phases"]:
        records = [row for row in rows if row.get("phase") == mode]
        proof = next((row for row in records if row["kind"] == "paper"), {})
        window = next((row for row in records if row["kind"] == "phase"), {})
        end = next((row for row in records if row["kind"] == "paperEnd"), {})
        if proof:
            document_ids.add(proof["documentId"])
        require(proof.get("background", {}).get("mode") == mode, f"{mode} 缺少背景回读")
        start = window.get("steadyAfter", 0)
        until = window.get("steadyUntil", 0)
        observed_until = min(until, end["t"] if end else max((r["t"] for r in records), default=0))
        require(bool(window) and bool(end) and end["t"] >= until > start, f"{mode} 稳态窗口未完成")
        operations = [r for r in records if r["kind"] == "op"]
        steady = [r for r in operations if start <= r["beginMs"] <= r["t"] <= until]
        writes = [r for r in steady if r["strokes"]]
        nav = [r for r in steady if r["action"] == "paperNavigation"]
        require(bool(writes) and bool(nav), f"{mode} 缺少稳态书写或导航")
        if info["input"] == "both":
            require({r["input"] for r in writes} == {"pen", "touch"}, f"{mode} 缺少笔或触摸书写")
        updates = [update for row in nav for update in row["updateMs"]]
        errors = [r for r in records if r["kind"] == "error"]
        result[mode] = dict(
            proof=proof, steadyStartMs=start, steadyEndMs=observed_until,
            steadySeconds=max(0, observed_until-start)/1000, completed=len(operations),
            operations=len(steady), excluded=len(operations)-len(steady),
            writing=len(writes), navigation=len(nav), inputs=Counter(r["input"] for r in writes),
            actions=Counter(r["action"] for r in steady),
            commitMs=distribution([r["commitMs"] for r in writes]),
            presentMs=distribution([r["presentMs"] for r in writes]),
            gestureMs=distribution([r["gestureMs"] for r in nav]),
            navigationUpdateMs=distribution(updates), navigationUpdatesOver50Ms=sum(v>50 for v in updates),
            navigationUpdatesOver100Ms=sum(v>100 for v in updates),
            writingPresentOver50Ms=sum(r["presentMs"]>50 for r in writes),
            writingPresentOver100Ms=sum(r["presentMs"]>100 for r in writes),
            timeouts=sum(any(term in r["message"] for term in (
                "timed out", "stroke commit and presentation", "pinch did not zoom")) for r in errors),
            errors=errors,
            slowestWrite=max(writes, key=lambda r: r["presentMs"], default=None),
            slowestNavigation=max(nav, key=lambda r: r["gestureMs"], default=None),
            slowestNavigationUpdate=max(nav, key=lambda r: max(r["updateMs"]), default=None))
    require(len(document_ids) == 1, "背景模式未使用同一文档")
    return dict(backgroundModes=result, display=display)


def render(r, samples):
    info, start = r["info"], r["start"]
    esc = lambda v: escape(str(v))
    mode = info["mode"]
    ok = r["verdict"] == "PASS"
    body = []
    for name, counts in r["phases"].items():
        body.append(f'<tr><td>{esc(NAMES.get(name, name))}</td><td>{counts["operations"]:,}</td>'
                    f'<td>{counts["strokes"]:,}</td></tr>')
    charts = []
    for key, title, scale in [("memoryKB", "PSS (MiB)" if mode != "windows" else "Private (MiB)", 1024),
                              ("graphicsKB", "Android 图形内存估算 (MiB)", 1024),
                              ("dedicatedKB", "Windows GPU 专用内存 (MiB)", 1024),
                              ("threads", "线程", 1), ("handles", "文件描述符" if mode != "windows" else "句柄", 1)]:
        if key not in r["resources"]:
            continue
        stats = r["resources"][key]
        points = " ".join(f'{i * 600 / max(1,len(samples)-1):.1f},{70 - 65 * v / max(1,stats["peak"]):.1f}'
                          for i, sample in enumerate(samples) if isinstance(v := sample.get(key), int))
        charts.append(f'<h3>{title}</h3><small>开始 {stats["first"]/scale:.1f}　峰值 {stats["peak"]/scale:.1f}'
                      f'　结束 {stats["last"]/scale:.1f}</small><svg viewBox="0 0 600 75">'
                      f'<polyline fill="none" stroke="#087c74" stroke-width="2" points="{points}"/></svg>')
    trend = r["presentTrend"]
    if trend:
        peak = max(1,max(trend))
        path = " ".join(f"{i*600/max(1,len(trend)-1):.1f},{70-65*v/peak:.1f}" for i,v in enumerate(trend))
        charts.insert(0, f'<h3>分段呈现 P95 (ms)</h3><small>峰值 {peak} · 每段约 {max(10,info["seconds"]/360):.1f} 秒</small>'
                         f'<svg viewBox="0 0 600 75"><polyline fill="none" stroke="#3460b4" stroke-width="2" points="{path}"/></svg>')
    timeline = "".join(f'<li>{e["t"]/1000:.1f} s · {esc(e["phase"])} · {esc(e["detail"])}</li>'
                       for e in r["timeline"][:50])
    cycle_names = dict(reattach="重挂载", background="切换前后台", reopen="关闭重开", recreate="重建 Activity", annotation="批注")
    cycles = "　".join(f"{esc(cycle_names.get(k,k))} {v}" for k,v in r["lifecycle"].items())
    messages = "".join(f'<p>{esc(v)}</p>' for v in r["failures"] + r["warnings"])
    cards = "".join(f"<div><small>{label}</small><strong>{esc(v)}</strong></div>" for label, v in [
        ("实测秒数", round(r["elapsedMs"]/1000, 1)), ("已提交笔数", r["strokes"]),
        ("提交 P95 (ms)", r["commitP95Ms"]), ("呈现 P95 (ms)", r["presentP95Ms"])])
    previews = r["previews"]
    ratio = "未测硬件加速" if r["accelerationRate"] is None else (
        f'加速正例抽查通过率 {r["accelerationRate"]:.1%}（{previews.get("seen",0)} / {r["accelerationProbes"]}）')
    line = r["lineP95Ms"]
    comparison = (f'同一直线场景，首尾各 {line["window"]} 次呈现 P95 为 {line["first"]} → {line["last"]} ms。'
                  if line else "直线抽样不足 40 次，无首尾对比。")
    source = " · ".join(f"{esc(k)} {n}" for k,n in r["inputs"].items())
    background = ""
    if "backgroundModes" in r:
        def latency(stats):
            return " / ".join(str(round(stats[key], 1)) if stats[key] is not None else "—"
                              for key in ("p50", "p95", "max"))

        rows = []
        for name, stats in r["backgroundModes"].items():
            rows.append(f'<tr><td>{esc(name)}</td><td>{stats["steadySeconds"]:.2f}</td>'
                        f'<td>{stats["writing"]} / {stats["navigation"]}</td>'
                        f'<td>{latency(stats["commitMs"])}</td><td>{latency(stats["presentMs"])}</td>'
                        f'<td>{latency(stats["gestureMs"])}</td><td>{latency(stats["navigationUpdateMs"])}</td>'
                        f'<td>{stats["navigationUpdatesOver50Ms"]} / {stats["timeouts"]}</td></tr>')
        background = ('<section><h2>背景稳态对比</h2><p>耗时单位为毫秒，依次为 P50、P95、最大值。</p>'
                      '<table><tr><th>背景</th><th>秒</th><th>书写 / 导航</th><th>提交</th><th>呈现</th>'
                      '<th>双指手势</th><th>导航更新</th><th>更新 >50 ms / 超时</th></tr>'
                      + "".join(rows) + '</table><small>导航更新包含注入节拍、消息处理和 DWM 同步等待。'
                      '相邻更新耗时可用于同负载对照。</small></section>')
    return f"""<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>Axiom 书写长稳报告</title>
<style>
body{{margin:4vh auto;padding:0 4%;max-width:880px;color:#162839;background:#f4f7fa;font:16px/1.6 system-ui;overflow-wrap:anywhere}}
section,div{{background:white;border:1px solid #e0e7eb;border-radius:12px;padding:18px;margin:12px 0}}
header{{display:flex;flex-wrap:wrap;gap:12px}} div{{flex:1;min-width:135px;margin:0}}
strong{{display:block;font-size:26px}} b{{color:{"#007263" if ok else "#b32132"}}}
small{{color:#52647a}}table,svg{{width:100%}} td,th{{text-align:right;padding:8px;border-bottom:1px solid #dde5eb}}
td:first-child,th:first-child{{text-align:left}}h2,h3{{margin:6px 0}}svg{{max-height:106px;background:#f6fafb}}
</style><h1>Axiom 书写长稳测试</h1><h2><b>{r["verdict"]}</b>　{LABELS[mode]}</h2>
<p>{esc(start.get("device", info.get("device", "")))} · {esc(info["profile"])} · 目标 {info["seconds"]} 秒</p>
<small>SDK {esc(start.get("sdk","—"))} · {esc(start.get("revision","—"))} · {esc(info["utc"])}</small>
{messages}<header>{cards}</header>{background}<section><h2>场景覆盖</h2>
<table><tr><th>场景</th><th>完成操作</th><th>提交笔数</th></tr>{"".join(body)}</table>
<p>{ratio} · 笔宽核对 {r["widthChecks"]} 次</p><p>输入 {source}</p>
<p>加速层像素可见 {previews.get("seen",0)} 次，确认未出现 {previews.get("absent",0)} 次。
未抽查 {previews.get("unchecked",0)} 次。恢复 {len(r["recoveries"])} 次。</p>
<p>加速通知 {r["previewEvents"]} 次 · SDK 恢复 {r["sdkRecoveries"] if r["sdkRecoveries"] is not None else "未提供"}
 · 主动等待和 SDK 回调分别计数，不相加。</p>
<p>{cycles}</p><ul>{timeline}</ul><p>{comparison}</p>
<small>取消不计笔数，并发计两笔。时间从派发抬笔到观察到提交和呈现，包含轮询与测试开销。
像素抽查无法衡量物理屏幕闪烁或端到端跟手延迟。</small></section>
<section><h2>进程资源 · {len(samples)} 次采样</h2>{"".join(charts)}
<small>按采样顺序展示。平台可能不报告独立图形内存或返回 0。不同阶段负载不同，首尾差值不单独作为内存泄漏判据。</small></section>
<small>运行编号 {esc(info["run"])} · 原始数据 events.jsonl · 统计 summary.json</small></html>"""


def write_report(directory):
    info = json.loads((directory / "run.json").read_text(encoding="utf-8"))
    path = directory / "events.jsonl"
    if path.exists():
        with path.open("rb") as rows:
            result, samples = summarize(info, rows)
    else:
        result, samples = summarize(info, ())
    (directory / "summary.json").write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
    (directory / "report.html").write_text(render(result, samples), encoding="utf-8")
    return result


if __name__ == "__main__":
    report = write_report(Path(sys.argv[1]))
    print(report["verdict"], *report["failures"], sep="\n")
    sys.exit(int(report["verdict"] == "FAIL"))
