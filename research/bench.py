"""Run later on the wired bench. Logs host monotonic times and both raw serial streams."""
import argparse,csv,queue,random,threading,time
from pathlib import Path
import serial

def listen(port,events,stop):
    while not stop.is_set():
        line=port.readline().decode(errors="replace").strip()
        if line: events.put((time.monotonic_ns(),port.port,line))

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--sender",default="COM9");p.add_argument("--receiver",default="COM10")
    p.add_argument("--runs",type=int,default=30);p.add_argument("--output",type=Path,required=True)
    args=p.parse_args()
    events=queue.Queue();stop=threading.Event()
    with args.output.open("x",newline="") as file,serial.Serial(args.sender,115200,timeout=.2) as sender,serial.Serial(args.receiver,115200,timeout=.2) as receiver:
        w=csv.writer(file);w.writerow(["run","policy","outage_s","host_ns","port","message"])
        def wait(seconds):
            end=time.monotonic()+seconds
            while time.monotonic()<end:
                try: row=events.get(timeout=.1)
                except queue.Empty: continue
                w.writerow([run,mode,duration,*row])
            file.flush()
        def command(port,text):
            w.writerow([run,mode,duration,time.monotonic_ns(),port.port,"CMD "+text])
            port.write((text+"\n").encode());port.flush()
        for port in (sender,receiver):threading.Thread(target=listen,args=(port,events,stop),daemon=True).start()
        rng=random.Random(2026)
        run=-1;mode="latest";duration=0
        wait(2);command(sender,"replay-n");wait(35)
        try:
            for run in range(args.runs):
                cases=[(m,d) for m in ("periodic","fifo","latest") for d in (0,10,60)]
                rng.shuffle(cases)
                for mode,duration in cases:
                    command(sender,mode);wait(5)
                    for _ in range(3):
                        command(sender,"clock");command(receiver,"clock");wait(.15)
                    if duration: command(receiver,"offline")
                    wait(duration/2);command(sender,"fault-ecg")
                    wait(1);command(sender,"restore-ecg");wait(max(0,duration/2-1))
                    command(receiver,"online");wait(90 if duration==60 else 20)
                    command(receiver,"drop-ack");wait(5)
        finally:
            command(receiver,"online");command(sender,"restore-ecg");command(sender,"live");stop.set()
if __name__=="__main__":main()
