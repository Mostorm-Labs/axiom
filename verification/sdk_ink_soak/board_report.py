"""Independent replay/validation of board evidence. No SDK binary is needed for replay."""
from collections import Counter, defaultdict
from html import escape
import json
from pathlib import Path
import sys

from report import percentile


ACTION_LABELS = {"ink":"粘贴笔迹","undo":"撤销","redo":"重做","background":"切换背景"}
FLAT_CHECK = [("add",25),("undo",-25),("redo",25),("undo",-25),
              ("sticky",1),("undo",-1),("row",0),("undo",0),("redo",0)]


def action_timings(events):
    # Subtract within each observation. The two marginal P95s need not be
    # from the same operation. The wait includes the controller polling delay.
    def stages(rows):
        return dict(commandP95=percentile([c for c,p in rows]),
                    waitP95=percentile([p-c for c,p in rows]),
                    presentP95=percentile([p for c,p in rows]))
    result=dict(count=len(events),**stages(events))
    if len(events)>=40:
        n=min(len(events)//2,100)
        result.update(window=n,first=stages(events[:n]),last=stages(events[-n:]))
    return result


def summarize(info, source):
    errors = [info["failure"]] if info.get("failure") else []
    warnings = []
    counts = Counter()
    phases, samples, milestones = [], [], []
    preview = defaultdict(list)
    commit, present, steady, nav = [], [], [], []
    actions=defaultdict(list)
    last = last_progress = index = objects = cycles = 0
    start, finish, saved = {}, {}, {}
    flat_ops, flat_verified = [], {}
    growth_done = None
    last_epoch = 0
    stable_memory = []

    def check(condition, detail):
        if not condition and len(errors)<12 and detail not in errors:
            errors.append(detail)

    for number,line in enumerate(source,1):
        try:
            event=json.loads(line)
            t=event["t"]
            kind=event["kind"]
            check(not finish, "结束后出现额外记录")
            check(isinstance(t,int) and last<=t, "事件时间错误")
            last=t
            if kind=="start":
                start=event
                check(number==1 and event["run"]==info["run"], "运行标识不一致")
                for key in ("platform","seconds","target","layout"):
                    check(event[key]==info[key],"参数不一致 / "+key)
                check(event["profile"]==info["cache"],"缓存档位不匹配")
                check(event.get("sdk") and event.get("revision"),"缺少 SDK 身份")
            elif kind=="phase":
                phases.append(event["phase"])
                if event["phase"]=="steady":
                    growth_done=t
            elif kind=="preview":
                epoch=event["epoch"]
                check(last_epoch<=epoch and epoch in (1,2),"发现过期画板通知")
                last_epoch=epoch
                group=preview[epoch]
                check(event["recoveryCount"] >= (group[-1]["recoveryCount"] if group else 0),"恢复计数倒退")
                if event["status"]=="unsupported":
                    check(event["reason"]=="deviceUnsupported" and event["recoveryCount"]==0,
                          "非加速设备回退原因或计数错误")
                check(event["status"] in ("unsupported","starting","ready","disabled","unavailable","detached"),
                      "未知或失败的加速回读")
                group.append(event)
            elif kind=="op":
                index+=1
                key=event["action"]
                check(event["index"]==index,"操作序号不连续")
                delta=event["delta"]
                if event["phase"]=="flatCheck":
                    check(phases[-1:]==["flatCheck"] and not flat_verified,"单层操作阶段错误")
                    flat_ops.append((key,delta))
                elif key=="groupBatch":
                    check(info["layout"]=="grouped" and delta==26,"分组批量错误")
                elif key=="add":
                    check(delta in (1,25),"单层批量错误")
                elif key=="undo":
                    check(delta in (-1,1),"撤销增量错误")
                elif key=="redo":
                    check(delta in (-1,1),"重做增量错误")
                else:
                    expected=1 if key in ("rectangle","ink","connector","table","sticky","duplicate","postRestore") else -1 if key=="delete" else 0
                    check(expected==delta, "意外的对象增量 / "+key)
                objects+=delta
                check(objects==event["objects"] and objects>=0,"对象总数不符")
                check(0<=event["commitMs"]<=event["presentMs"],"命令和呈现时间不一致")
                counts[key]+=1
                commit.append(event["commitMs"])
                present.append(event["presentMs"])
                if event["phase"]=="steady":
                    steady.append(event["presentMs"])
                    actions[key].append((event["commitMs"],event["presentMs"]))
            elif kind=="navigation":
                check(event["objects"]==objects and event["ms"]>=0,"导航改变对象总数")
                if start.get("navigation")=="roundTrip":
                    a,b=event["camera"],event["restored"]
                    check(event["zoomedScale"]>a["scale"]>0 and a["scale"]==b["scale"] and
                          all(abs(a[k]-b[k])<.001 for k in ("x","y")),"导航未缩放或未回到起始镜头")
                nav.append(event["ms"])
                if event["phase"]=="steady":
                    cycles+=1
            elif kind=="restored":
                check(not saved and event["objects"]==objects==5 and event["snapshotBytes"]>0
                      and event["pngBytes"]>8,"恢复证据错误")
                saved=event
            elif kind=="flatVerified":
                check(info["layout"]=="flat" and not flat_verified and phases[-1:]==["flatCheck"]
                      and event["phase"]=="flatCheck" and event["objects"]==objects==info["target"]
                      and event["snapshotBytes"]>0 and event["pngBytes"]>8
                      and event["commits"]==len(FLAT_CHECK) and event["duplicates"]==1
                      and event["echoes"]==0,"目标规模快照或同步证据错误")
                flat_verified=event
            elif kind=="sample":
                key="heapKB" if info["platform"]=="web" else "memoryKB"
                check(event[key]>0 and event["objects"]==objects,"采样范围错误")
                check(int(event["cache"]["canonicalBytes"])>=0,"无效缓存数据")
                check(t-(samples[-1]["t"] if samples else 0)<=30000, "资源采样中断")
                if event["phase"]=="steady":
                    stable_memory.append(event[key])
                samples.append(event)
            elif kind=="milestone":
                check(event["objects"]==objects,"里程碑计数不匹配")
                milestones.append(objects)
            elif kind=="finish":
                finish=event
                check(event["operations"]==index and event["cycles"]==cycles and cycles>0,"收尾计数不一致")
                check(event["objects"]==objects==info["target"], "目标对象数未达到")
                check(t>=info["seconds"]*1000,"提前结束")
            elif kind=="error":
                check(False, f'{t/1000:.1f} s / {event["message"]}')
            else:
                check(False,"未知事件 / "+kind)
            if kind in ("op","navigation","phase","finish"):
                check(t-last_progress<=70000,"操作停滞超过 70 秒")
                last_progress=t
        except (ValueError,TypeError,KeyError,UnicodeError) as exc:
            errors.append(f"无效事件行 {number} / {exc}")
            break
    check(start and finish and saved, "缺少起止或快照恢复记录")
    expected_phases=["edit","restore","growth","steady"]
    if info["layout"]=="flat":
        expected_phases.append("flatCheck")
        check(flat_ops==FLAT_CHECK and flat_verified,"缺少目标规模的单层编辑、恢复或同步验证")
    check(phases==expected_phases,"测试阶段不完整")
    for name in ("rectangle","style","move","resize","duplicate","delete","undo","redo","connector",
                 "curve","table","row","sticky","ink","postRestore","background"):
        check(counts[name]>0,"未覆盖 / "+name)
    expected=sorted({n for n in (100,1000,5000,10000,info["target"]) if n<=info["target"]})
    check(milestones==expected,"规模检查点不完整")
    check(len(samples)>=2 and last-samples[-1]["t"]<=30000,"资源记录不足")
    if info["platform"]=="android":
        check(set(preview)=={1,2},"缺少 Android 加速订阅")
        for entries in preview.values():
            check([e["enabled"] for e in entries if e["enabled"] is not None][:3]==[True,False,True],
                  "加速开关回读顺序错误")
    elif preview:
        errors.append("意外的专用加速事件")
    resources=[s.get("memoryKB",s.get("heapKB",0))/1024 for s in samples]
    memory = [round(m,1) for m in resources]
    raf=[s["rafP95"] for s in samples if s.get("rafP95") is not None and s["phase"]=="steady"]
    if len(steady)>=40:
        window=min(len(steady)//2,100)
        a,b=percentile(steady[:window]),percentile(steady[-window:])
        if b>a*1.2:
            warnings.append(f"目标规模下，首尾各 {window} 次呈现 P95 从 {a} 增至 {b} ms")
    if len(stable_memory)>=15:
        early=percentile(stable_memory[:5],50)
        late=percentile(stable_memory[-5:],50)
        if late>early*1.2:
            warnings.append(f"目标规模下内存首尾 5 次采样中位数从 {early/1024:.1f} 增至 {late/1024:.1f} MiB，需复核")
    reasons=Counter(e["reason"] or e["status"] for group in preview.values() for e in group)
    return dict(info=info, verdict="FAIL" if errors else "PASS",failures=errors,warnings=warnings,
                elapsedMs=last, start=start, operations=index, actions=counts, objects=objects,
                groups=counts["groupBatch"], milestones=milestones, growthDoneMs=growth_done,
                restore=saved, flatVerified=flat_verified, navigation=len(nav), cycles=cycles, preview=reasons,
                recoveries=sum(g[-1]["recoveryCount"] for g in preview.values()),
                samples=len(samples), memoryMiB=memory, commitP95=percentile(commit),
                presentP95=percentile(present), steadyP95=percentile(steady), navigationP95=percentile(nav),
                steadyRafP95Median=percentile(raf,50), steadyDurations=steady,
                steadyActions={k:action_timings(v) for k,v in actions.items()})


def timing_table(actions):
    if not actions:
        return ""
    rows=[]
    for key,stats in actions.items():
        trend="—"
        if "window" in stats:
            trend=f'{stats["first"]["presentP95"]} → {stats["last"]["presentP95"]}（各 {stats["window"]} 次）'
        rows.append(f'<tr><th>{escape(ACTION_LABELS.get(key,key))}</th><td>{stats["count"]}</td>'
                    f'<td>{stats["commandP95"]}</td><td>{stats["waitP95"]}</td>'
                    f'<td>{stats["presentP95"]}</td><td>{trend}</td></tr>')
    return ('<h3>稳态操作 P95（毫秒）</h3><table><thead><tr><th>操作</th><th>次数</th>'
            '<th>命令返回</th><th>返回后等待</th><th>开始至呈现</th><th>首尾呈现</th></tr></thead>'
            f'<tbody>{"".join(rows)}</tbody></table><small>等待包含状态轮询。各列独立取分位数。</small>')


def plot(values):
    if not values:
        return ""
    peak=max(max(values),1)
    step=max(1,len(values)//350)
    data=[max(values[i:i+step]) for i in range(0,len(values),step)]
    points=" ".join(f"{i*500/max(1,len(data)-1):.1f},{66-v*60/peak:.1f}" for i,v in enumerate(data))
    return f'<svg viewBox="0 0 500 70"><polyline points="{points}" stroke="#14776e" stroke-width="1.8" fill="none"/></svg>'


def render(results, issues, history=None):
    esc=lambda value: escape(str(value))
    rows, cards = [], []
    for r in results:
        info=r["info"]
        name=esc(info["name"])
        verdict=r["verdict"]
        mode={"web":"JS 堆","ios":"物理内存占用","android":"PSS"}[info["platform"]]
        memory=r["memoryMiB"]
        msgs="".join(f'<p class="FAIL">{esc(m)}</p>' for m in r["failures"])
        msgs+="".join(f'<p class="review">{esc(m)}</p>' for m in r["warnings"])
        if "previous" in r:
            msgs+=f'<p>首次运行失败，保留原始记录。此行显示单独复测结果。{esc(r["previous"])}</p>'
        duration=r["elapsedMs"]/1000
        peak=max(memory,default=0)
        reasons="、".join(f"{esc(k)} × {n}" for k,n in r["preview"].items())
        recovery=f'加速通知 {reasons} · SDK 恢复 {r["recoveries"]} 次' if reasons else "无专用加速订阅"
        trajectory="缩放后逐次校验镜头回位" if r["start"].get("navigation")=="roundTrip" else "旧轨迹，未校验镜头回位"
        flat=r.get("flatVerified")
        proof=(f'<p>单层 {flat["objects"]:,} 个对象 · 快照 {flat["snapshotBytes"]:,} B · '
               f'远端提交 {flat["commits"]} 次 · 重复投递 {flat["duplicates"]} 次 · '
               f'本地回发 {flat["echoes"]} 次</p>') if flat else ""
        note=" · 复核" if r["warnings"] else ""
        note+=" · 复测" if "previous" in r else ""
        rows.append(f'<tr><th>{name}</th><td class="{verdict}">{verdict}{note}</td><td>{duration:.1f}</td>'
                    f'<td>{r["objects"]:,}</td><td>{r["operations"]:,}</td><td>{r["navigation"]:,}</td>'
                    f'<td>{r["steadyP95"] if r["steadyP95"] is not None else "—"}</td>'
                    f'<td>{peak} {mode}</td></tr>')
        cards.append(f'''<section><h2>{name} · {esc(info["platform"])}　<span class="{verdict}">{verdict}</span></h2>
<small>{esc(r["start"].get("sdk","—"))} · {esc(r["start"].get("revision","—"))}</small>{msgs}
<p>规模 {esc(" → ".join(map(str,r["milestones"])))}　组对象 {r["groups"]}　稳态循环 {r["cycles"]}　快照 {r["restore"].get("snapshotBytes",0)} B　{trajectory}</p>
{proof}<p>{recovery}</p><div><article>{mode} · {r["samples"]} 次采样，峰值 {peak} MiB{plot(memory)}</article>
<article>目标规模下命令到呈现 · P95 {r["steadyP95"] or "—"} ms{plot(r["steadyDurations"])}</article></div>
{timing_table(r.get("steadyActions"))}
<small>全程命令返回 P95 {r["commitP95"]} ms · 全程呈现 P95 {r["presentP95"]} ms · 导航循环 P95 {r["navigationP95"]} ms</small></section>''')
    return f'''<!doctype html><html lang="zh"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Axiom · 画板长稳</title><style>
body{{font:15px/1.6 system-ui;color:#192e40;background:#f1f5f9;max-width:1090px;margin:40px auto;padding:0 3%}}
section,header{{background:white;border:1px solid #dce5ec;border-radius:16px;padding:20px;margin:16px 0;overflow:auto}}
h2{{margin:0}}table{{width:100%;white-space:nowrap;border-collapse:collapse}}th,td{{text-align:left;padding:10px;border-bottom:1px solid #e4ebf2}}
.PASS{{color:#00735f}}.FAIL{{color:#b31d36}}.review{{color:#884800;background:#fff3d6;padding:6px 10px;border-radius:5px}}small{{color:#466278;overflow-wrap:anywhere}}div{{display:flex;flex-wrap:wrap;gap:12px}}
article{{flex:1;min-width:240px;background:#f6fafb;padding:12px}}svg{{width:100%;display:block}}p{{margin:10px 0}}</style>
<h1>Axiom · 画板长稳测试</h1>
<header><b>{sum(r["verdict"]=="PASS" for r in results)} / {len(results)} {"轮" if history else "端"}完成检查</b>
<p class="FAIL">{esc(" · ".join(issues))}</p>
{history or ""}
<table><tr><th>设备</th><th>结果</th><th>时长 s</th><th>对象</th><th>操作</th><th>导航</th><th>稳态 P95 ms</th><th>峰值 MiB</th></tr>{"".join(rows)}</table>
<p>通过表示完整执行功能检查，性能复核项单独列出。公开控制器驱动真实 Demo。计时含桥接和轮询。内存口径因平台而异。分组场景的每批 26 个对象含 25 个矩形和 1 个组。</p>
<small>原生输入、真笔到屏幕延迟、硬件加速像素和物理屏幕闪烁需独立验证。曲线按采样顺序显示，密集时取分段峰值。</small>
</header>{"".join(cards)}</html>'''


def read_evidence(directory):
    info=json.loads((directory/"run.json").read_text())
    events=directory/"events.jsonl"
    if events.exists():
        with events.open("rb") as rows:
            return summarize(info,rows)
    return summarize(info,())


def evaluate(directory):
    result=read_evidence(directory)
    (directory/"summary.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding="utf-8")
    (directory/"report.html").write_text(render([result],[]),encoding="utf-8")
    return result


def history_metrics(base,trial):
    if base["verdict"]!="PASS" or trial["verdict"]!="PASS":
        raise ValueError("History requires two complete, passing runs")
    a,b=base["info"],trial["info"]
    if a["run"]==b["run"]:
        raise ValueError("History requires distinct runs")
    for key in ("platform","target","layout","seconds","cache","device"):
        if a.get(key)!=b.get(key):
            raise ValueError("Different history inputs: "+key)
    # A single-target Chrome job uses 'web' while the device matrix uses 'Chrome'.
    if a["name"]!=b["name"] and not (a["platform"]=="web" and {a["name"],b["name"]}=={"Chrome","web"}):
        raise ValueError("Different device names")
    if base["start"].get("navigation")!=trial["start"].get("navigation"):
        raise ValueError("Different navigation trajectories")
    if base["groups"]!=trial["groups"] or base["steadyActions"].keys()!=trial["steadyActions"].keys():
        raise ValueError("Different group count or steady workload")
    def measures(r):
        values={k:r[k] for k in ("steadyP95","navigationP95","growthDoneMs","cycles")}
        values["peakMiB"]=max(r["memoryMiB"])
        for action,stats in r["steadyActions"].items():
            for field in ("count","commandP95","waitP95","presentP95"):
                values[action+"."+field]=stats[field]
        return values
    before,after=measures(base),measures(trial)
    return {k:dict(before=v,after=after[k],delta=round(after[k]-v,2))
            for k,v in before.items() if v is not None and after[k] is not None}


def compare_history(baseline,directory,output):
    # Older summary files lack stage timings. Recompute from the raw rows, read-only.
    base,trial=read_evidence(baseline),read_evidence(directory)
    metrics=history_metrics(base,trial)
    labels={"steadyP95":"稳态呈现 P95","navigationP95":"导航循环 P95","growthDoneMs":"达到目标时刻",
            "cycles":"稳态循环次数","peakMiB":"内存峰值 MiB","count":"次数","commandP95":"命令返回 P95",
            "waitP95":"返回后等待 P95","presentP95":"开始至呈现 P95"}
    rows=[]
    for key,value in metrics.items():
        action,_,field=key.rpartition(".")
        name=ACTION_LABELS.get(action,action)+" "+labels[field]
        rows.append(f'<tr><th>{escape(name)}</th><td>{value["before"]}</td><td>{value["after"]}</td>'
                    f'<td>{value["delta"]:+}</td></tr>')
    def identity(r):
        dirty={True:"本地改动",False:"干净构建"}.get(r["start"].get("dirty"),"构建状态未知")
        return escape(f'{r["start"]["sdk"]} · {r["start"]["revision"][:12]} · {dirty} · {r["info"]["run"]}')
    history=f"""<h2>历史对照</h2><p>基线 {identity(base)}<br>本轮 {identity(trial)}</p>
<p>时间单位为毫秒。差值等于本轮减去基线。运行记录无法确认硬件、温度和后台负载相同。</p>
<table><tr><th>指标</th><th>基线</th><th>本轮</th><th>差值</th></tr>{"".join(rows)}</table>"""
    output.mkdir(parents=True,exist_ok=False)
    data=dict(baseline=base,candidate=trial,metrics=metrics)
    (output/"summary.json").write_text(json.dumps(data,indent=2,ensure_ascii=False),encoding="utf-8")
    (output/"report.html").write_text(render([base,trial],[],history),encoding="utf-8")


def compare(root,results):
    issues=[]
    if len({r["start"].get("navigation") for r in results if r["start"]})>1:
        issues.append("导航轨迹不同，不能直接比较")
    if not results or len({(r["start"].get("sdk"),r["start"].get("revision")) for r in results})!=1:
        issues.append("不同 SDK 版本或提交，不能直接比较")
    if len({tuple(r["info"][k] for k in ("target","seconds","layout","cache")) for r in results})!=1:
        issues.append("各端负载配置不一致")
    ok=not issues and all(r["verdict"]=="PASS" for r in results)
    (root/"report.html").write_text(render(results,issues),encoding="utf-8")
    (root/"summary.json").write_text(json.dumps(dict(verdict="PASS" if ok else "FAIL",issues=issues,
                                                devices=results),indent=2,ensure_ascii=False),encoding="utf-8")
    return int(not ok)


def with_retry(result, retry):
    if result["verdict"]!="FAIL" or retry["verdict"]!="PASS":
        raise ValueError("Only a successful retry of a failed job may replace the displayed result")
    if result["info"]["run"]==retry["info"]["run"]:
        raise ValueError("Expected a distinct rerun")
    if result["start"] and result["start"].get("navigation")!=retry["start"].get("navigation"):
        raise ValueError("Incompatible retry: navigation")
    for key in ("name","platform","layout","seconds","target","cache","port"):
        if result["info"].get(key)!=retry["info"].get(key):
            raise ValueError("Incompatible retry: "+key)
    return dict(retry,previous=result["info"]["run"]+" / "+result["failures"][0])


if __name__=="__main__":
    import argparse
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    p.add_argument("--retry", action="append", default=[], metavar="[NAME=]DIR",
                   help="completed rerun, optionally map a standalone target back to a matrix name")
    p.add_argument("--output",type=Path,help="new combined report directory")
    p.add_argument("--baseline",type=Path,help="read-only history comparison with a previous device run")
    args=p.parse_args()
    if args.baseline:
        if args.retry or not args.output:
            p.error("--baseline requires --output and cannot be used with --retry")
        try:
            compare_history(args.baseline,args.directory,args.output)
        except (ValueError,OSError) as exc:
            p.error(str(exc))
        sys.exit(0)
    if (args.directory/"run.json").exists():
        sys.exit(int(evaluate(args.directory)["verdict"]!="PASS"))
    results=[evaluate(path.parent) for path in sorted(args.directory.glob("*/run.json"))]
    if args.retry and args.output is None:
        p.error("Keep the first report. Pass --output for a combined retry report")
    for argument in args.retry:
        alias, sep, directory = argument.partition("=")
        retry=evaluate(Path(directory if sep else argument))
        if sep:
            if retry["info"]["name"] != retry["info"]["platform"]:
                p.error("Only the default single-target name may be mapped")
            retry=dict(retry,info=dict(retry["info"],name=alias,originalName=retry["info"]["name"]))
        match=next((r for r in results if r["info"]["name"]==retry["info"]["name"]),None)
        if not match: p.error("Unknown retry target")
        results[results.index(match)] = with_retry(match,retry)
    if args.output: args.output.mkdir(parents=True,exist_ok=False)
    sys.exit(compare(args.output or args.directory,results))
