from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import board_driver as driver
import board_report as report
import run
import test_soak


def ink_data():
    example=test_soak.EvidenceTests()
    example.setUp()
    return example


class DriverTests(unittest.TestCase):
    @patch.object(driver, "command")
    def test_distinct_ports_and_ambiguous_devices(self, command):
        command.return_value = (b"List of devices attached\none device model:Pixel_7 product:panther\n"
                                b"two device model:Pixel_7 product:panther\nthree offline model:Other\n")
        with self.assertRaises(ValueError):
            driver.AndroidBoard({"device":"Pixel_7","port":5046}, Path("."),"a")
        host=driver.AndroidBoard({"device":"two","port":5046}, Path("."),"a")
        self.assertEqual(host.adb,["adb","-P","5046","-s","two"])
        self.assertEqual(command.call_args.args[0],["adb","-P","5046","devices","-l"])

    @patch.object(run,"execute")
    def test_ink_probe_nondefault_port(self, execute):
        execute.side_effect=[b"List of devices attached\none device\n", b"S65\n"]
        self.assertEqual(run.serial("adb","S65",5042),"one")
        self.assertTrue(all(c.args[:3]==("adb","-P","5042") for c in execute.call_args_list))

    def test_matrix_refuses_duplicate_device_or_unsafe_path(self):
        d={"platform":"ios","device":"pad","name":"one"}
        driver.validate([d])
        for devices in ([],[d,dict(d,name="two")],[dict(d,name="../test")],[dict(d,device="")],
                        [dict(d,platform="web")],[d,dict(d,name="ONE",device="another")]):
            with self.subTest(devices=devices),self.assertRaises(ValueError):
                driver.validate(devices)


class NotificationTests(unittest.TestCase):
    def test_recovery_between_two_ready_observations(self):
        ink=ink_data()
        ink.events[0]["previewEvents"]=True
        event=dict(kind="inkStatus",t=10,status="ready",recoveryCount=0,enabled=True,epoch=1,
                   phase="continuous",reason=None)
        ink.events[2:2]=[event,dict(event,t=11,recoveryCount=1)]
        summary=ink.result()
        self.assertEqual(summary["verdict"],"PASS")
        self.assertEqual(summary["sdkRecoveries"],1)
        self.assertEqual(summary["recoveries"],[])
        ink.events.insert(4,dict(event,t=12))
        self.assertEqual(ink.result()["verdict"],"FAIL")

    def test_missing_notification_is_not_zero_recoveries(self):
        ink=ink_data()
        self.assertIsNone(ink.result()["sdkRecoveries"])
        ink.events[0]["previewEvents"]=True
        self.assertEqual(ink.result()["verdict"],"FAIL")


class BoardTests(unittest.TestCase):
    def setUp(self):
        self.info=dict(platform="ios",name="tablet",layout="grouped",cache="default",run="run",
                       seconds=10,target=100)
        self.rows=[dict(kind="start",platform="ios",layout="grouped",sdk="2.2.0.0",revision="rev",
                        profile="default",run="run",seconds=10,target=100,t=0)]
        count=index=0
        def add(kind,**data):
            self.rows.append(dict(kind=kind,t=len(self.rows)*5,phase=phase,objects=count,**data))
        def op(key,delta):
            nonlocal count,index
            count+=delta
            index+=1
            add("op",action=key,index=index,delta=delta,commitMs=1,presentMs=4)
        phase="edit"
        add("phase")
        add("sample",memoryKB=1024,cache=dict(canonicalBytes="2048"))
        for action,n in (("rectangle",1),("style",0),("resize",0),("move",0),("duplicate",1),
                         ("delete",-1),("undo",1),("redo",-1),("ink",1),("connector",1),
                         ("curve",0),("table",1),("row",0),("sticky",1),("background",0)):
            op(action,n)
        phase="restore"
        add("phase")
        add("restored",snapshotBytes=200,pngBytes=10)
        op("postRestore",1)
        phase="growth"
        add("phase")
        while count<100:
            op("add",25 if count<=75 else 1)
        add("milestone")
        phase="steady"
        add("phase")
        add("navigation",ms=45)
        add("sample",memoryKB=2048,cache=dict(canonicalBytes="5000"))
        add("finish",operations=index,cycles=1)
        self.rows[-1]["t"]=10010

    def result(self):
        return report.summarize(self.info,map(json.dumps,self.rows))

    def test_complete_and_failed_evidence(self):
        self.assertEqual(self.result()["verdict"],"PASS")
        for key in ("restored","finish","navigation","milestone","op","start"):
            with self.subTest(key=key):
                i=next(i for i,row in enumerate(self.rows) if row["kind"]==key)
                old=self.rows.pop(i)
                self.assertEqual(self.result()["verdict"],"FAIL")
                self.rows.insert(i,old)

    def test_flat_requires_a_second_checkpoint_and_exact_remote_replay_at_target(self):
        self.info["layout"]=self.rows[0]["layout"]="flat"
        self.assertEqual(self.result()["verdict"],"FAIL")
        finish=self.rows.pop()
        self.rows.append(dict(kind="phase",phase="flatCheck",t=500,objects=100))
        objects=100
        for action,delta in (("add",25),("undo",-25),("redo",25),("undo",-25),
                             ("sticky",1),("undo",-1),("row",0),("undo",0),("redo",0)):
            objects+=delta
            finish["operations"]+=1
            self.rows.append(dict(kind="op",phase="flatCheck",t=510,index=finish["operations"],
                                  action=action,delta=delta,objects=objects,commitMs=2,presentMs=4))
        verification=dict(kind="flatVerified",phase="flatCheck",t=520,objects=100,
                          snapshotBytes=900,pngBytes=100,commits=9,duplicates=1,echoes=0)
        self.rows.extend([verification,finish])
        self.assertEqual(self.result()["verdict"],"PASS")
        for key,wrong in (("objects",99),("snapshotBytes",0),("pngBytes",0),
                          ("commits",8),("duplicates",0),("echoes",1)):
            with self.subTest(key=key):
                self.rows[-2]=dict(verification,**{key:wrong})
                self.assertEqual(self.result()["verdict"],"FAIL")
        self.rows[-2]=verification
        self.rows[-3]["action"]="move"
        self.assertEqual(self.result()["verdict"],"FAIL")

    def test_counterfeit_success(self):
        for row,key,wrong in [(0,"run","another"),(-1,"objects",999),(-1,"t",9900),
                              (3,"objects",0), (3,"presentMs",0)]:
            old=self.rows[row][key]
            self.rows[row][key]=wrong
            self.assertEqual(self.result()["verdict"],"FAIL")
            self.rows[row][key]=old

    def test_steady_wait_is_per_event_and_compares_like_actions_only(self):
        finish=self.rows.pop()
        for name,delta,returned,presented in (("ink",1,3,43),("undo",-1,600,604),
                                              ("ink",1,98,100),("undo",-1,610,615)):
            finish["operations"]+=1
            self.rows.append(dict(kind="op",phase="steady",t=800,index=finish["operations"],
                                  action=name,delta=delta,objects=101 if delta==1 else 100,
                                  commitMs=returned,presentMs=presented))
        self.rows.append(finish)
        result=self.result()
        self.assertEqual(result["verdict"],"PASS")
        ink=result["steadyActions"]["ink"]
        self.assertEqual((ink["count"],ink["commandP95"],ink["waitP95"],ink["presentP95"]),
                         (2,98,40,100))
        self.assertEqual(result["steadyActions"]["undo"]["waitP95"],5)
        self.assertNotIn("background",result["steadyActions"])

    def test_navigation_must_return_to_fitted_camera_and_use_matching_trajectory(self):
        legacy=self.result()
        self.rows[0]["navigation"]="roundTrip"
        nav=next(row for row in self.rows if row["kind"]=="navigation")
        camera=dict(scale=.25,x=30,y=-40)
        nav.update(camera=camera,zoomedScale=.28,restored=dict(camera,x=31))
        self.assertEqual(self.result()["verdict"],"FAIL")
        nav["restored"]=camera.copy()
        current=self.result()
        self.assertEqual(current["verdict"],"PASS")
        with tempfile.TemporaryDirectory() as output:
            self.assertEqual(report.compare(Path(output),[legacy,current]),1)
        with self.assertRaises(ValueError):
            report.with_retry(dict(legacy,verdict="FAIL",info=dict(self.info,run="first")),current)
        nav["zoomedScale"]=camera["scale"]
        self.assertEqual(self.result()["verdict"],"FAIL")

    def test_android_requires_two_distinct_subscriptions(self):
        self.info["platform"]=self.rows[0]["platform"]="android"
        self.assertEqual(self.result()["verdict"],"FAIL")
        def notification(epoch,enabled):
            return dict(kind="preview",status="unsupported",reason="deviceUnsupported",recoveryCount=0,
                        enabled=enabled,t=1,epoch=epoch)
        self.rows[1:1]=[notification(i,v) for i in (1,2) for v in (True,False,True)]
        self.assertEqual(self.result()["verdict"],"PASS")
        self.rows[6]["recoveryCount"]=1
        self.assertEqual(self.result()["verdict"],"FAIL")

    def test_replay_and_cross_build_verdict(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            (root/"run.json").write_text(json.dumps(self.info))
            (root/"events.jsonl").write_text("\n".join(map(json.dumps,self.rows)))
            result=report.evaluate(root)
            other=deepcopy(result)
            other["start"]["revision"]="different"
            self.assertEqual(report.compare(root,[result,other]),1)
            self.assertEqual(report.compare(root,[result]),0)
            self.assertTrue((root/"report.html").is_file())

    def test_history_compares_separate_builds_without_rewriting_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            base,trial,out=[Path(temp)/x for x in ("base","trial","diff")]
            for folder,ms in ((base,4),(trial,6)):
                folder.mkdir()
                rows=deepcopy(self.rows)
                rows[0].update(run=folder.name,revision=folder.name)
                rows[-1]["operations"]+=1
                rows.insert(-1,dict(kind="op",phase="steady",action="background",t=900,
                                     index=rows[-1]["operations"],delta=0,objects=100,
                                     commitMs=2,presentMs=ms))
                (folder/"run.json").write_text(json.dumps(dict(self.info,run=folder.name)))
                (folder/"events.jsonl").write_text("\n".join(map(json.dumps,rows)))
                (folder/"summary.json").write_text("original")
            report.compare_history(base,trial,out)
            data=json.loads((out/"summary.json").read_text())
            self.assertEqual(data["metrics"]["steadyP95"],dict(before=4,after=6,delta=2))
            self.assertEqual(data["metrics"]["background.waitP95"]["delta"],2)
            self.assertIn("历史对照",(out/"report.html").read_text())
            for folder in (base,trial):
                self.assertEqual((folder/"summary.json").read_text(),"original")
                self.assertFalse((folder/"report.html").exists())
            with self.assertRaises(FileExistsError):
                report.compare_history(base,trial,out)

    def test_history_rejects_different_workloads_and_failed_runs(self):
        base=self.result()
        other=deepcopy(base)
        other["info"]["run"]="trial"
        for group,key,value in [("info","platform","android"),("info","name","other"),
                                 ("info","seconds",20),("info","layout","flat"),
                                 ("info","cache","small"),("info","target",250),
                                 ("start","navigation","roundTrip"),("info","run","run")]:
            changed=deepcopy(other)
            changed[group][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):
                report.history_metrics(base,changed)
        with self.assertRaises(ValueError):
            report.history_metrics(base,dict(other,verdict="FAIL"))

    def test_retry_retains_failure_and_matches_load(self):
        good=self.result()
        original=dict(good,info=dict(good["info"],run="first"),verdict="FAIL",failures=["stalled"])
        self.assertIn("stalled",report.with_retry(original,good)["previous"])
        with self.assertRaises(ValueError):
            report.with_retry(original,dict(good,info=dict(good["info"],target=1000)))
