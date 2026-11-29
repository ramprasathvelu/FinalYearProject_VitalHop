"""Reduce captured board logs; all timing values use milliseconds."""
import argparse,math
from pathlib import Path
import numpy as np
import pandas as pd

def airtime_ms(length):
    # Explicit header, CRC on, SF7, 125 kHz, CR 4/5, eight-symbol preamble.
    payload_symbols=8+max(math.ceil((8*length-28+28+16)/28)*5,0)
    return (8+4.25+payload_symbols)*128/125

def summarize(g):
    stamps={}; offsets={}; sent=set(); received=set(); on_air=0; retries=0; duplicates=0
    fresh=[]; rtts=[]; delays=[]; errors=[]; events=set(); accepted_events=set()
    restored=None; first=None; previous=None; calibration_age=[]
    for row in g.itertuples():
        host=row.host_ns/1e6; msg=row.message.strip(); port=row.port
        if msg=="CMD clock": stamps[port]=host
        if msg=="CMD online" and restored is None: restored=host
        fields=msg.split(","); tag=fields[0]
        if tag=="CLOCK" and port in stamps:
            uncertainty=(host-stamps[port])/2
            if port not in offsets or uncertainty<offsets[port][1]:
                offsets[port]=((host+stamps[port])/2-int(fields[1]),uncertainty)
        elif tag=="SEND":
            _,session,seq,when,attempt,length,kind=fields
            sent.add((session,seq));on_air+=airtime_ms(int(length));retries+=int(attempt)>1
            if kind=="2":events.add((session,seq))
            previous=port
        elif tag=="ACK_TX":on_air+=airtime_ms(int(fields[3]))
        elif tag=="TX" and fields[-1]=="1":rtts.append(int(fields[-2]))
        elif tag=="RX" and len(fields)==12:
            _,arrival,session,seq,kind,captured,transmitted,rtt,attempt,dup,condition,source=fields
            received.add((session,seq));duplicates+=int(dup)
            if kind=="2":accepted_events.add((session,seq))
            if port in offsets and previous in offsets:
                delay=int(arrival)+offsets[port][0]-int(transmitted)-offsets[previous][0]
                errors.append(offsets[port][1]+offsets[previous][1]);delays.append(delay)
                calibration_age.append(max(host-stamps[port],host-stamps[previous]))
            if restored and kind=="1" and int(condition)>0 and dup=="0":
                # Data age at dispatch; RX UART observation additionally includes transport.
                age=int(transmitted)-int(captured)
                if 0<=age<=12000 and int(transmitted)-int(captured)<=2000:
                    if first is None:first=host-restored
                    fresh.append(age)
    return dict(transmitted_ids=len(sent),delivered_ids=len(sent&received),attempt_retries=retries,
                duplicate_packets=duplicates,event_ids_sent=len(events),event_ids_delivered=len(events&accepted_events),
                estimated_airtime_ms=on_air,recovery_observed_ms=first,
                median_ack_rtt_ms=np.median(rtts) if rtts else None,
                median_one_way_estimate_ms=np.median(delays) if delays else None,
                clock_alignment_halfwidth_ms=np.median(errors) if errors else None,
                max_calibration_age_ms=max(calibration_age) if calibration_age else None)

if __name__=="__main__":
    parser=argparse.ArgumentParser();parser.add_argument("log",type=Path);args=parser.parse_args()
    raw=pd.read_csv(args.log); rows=[]
    for (run,policy,outage),group in raw[raw.run>=0].groupby(["run","policy","outage_s"]):
        rows.append(dict(run=run,policy=policy,outage_s=outage,**summarize(group)))
    per_run=pd.DataFrame(rows)
    per_run.to_csv(args.log.with_suffix(".runs.csv"),index=False)
    summary=per_run.groupby(["policy","outage_s"]).recovery_observed_ms.agg(
        observed="count",median_ms="median",p95_ms=lambda x:x.quantile(.95))
    summary.to_csv(args.log.with_suffix(".recovery.csv"));print(summary)
