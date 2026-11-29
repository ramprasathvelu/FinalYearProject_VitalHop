"""Fetch the published WFDB files atomically. Restarting resumes completed files."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.request import urlopen
import shutil
import time

ROOT = Path(__file__).resolve().parent / "data"

def fetch(path, url):
    if path.exists():
        return
    for attempt in range(4):
        try:
            with urlopen(url, timeout=90) as src, path.with_suffix(".part").open("wb") as dst:
                shutil.copyfileobj(src, dst)
                if src.headers.get("Content-Length") and dst.tell() != int(src.headers["Content-Length"]):
                    raise IOError("Truncated download")
            path.with_suffix(".part").replace(path)
            return
        except OSError:
            if attempt == 3:
                raise
            time.sleep(2 ** attempt)

def record(item):
    directory, base, name = item
    for ext in ("hea", "atr", "dat"):
        fetch(directory / f"{name}.{ext}", f"{base}/{name}.{ext}")
    print(directory.name, name, flush=True)

if __name__ == "__main__":
    for db in ("ltafdb", "afdb"):
        directory = ROOT / db
        directory.mkdir(parents=True, exist_ok=True)
        base = f"https://physionet.org/files/{db}/1.0.0"
        fetch(directory / "RECORDS", base + "/RECORDS")
        names = (directory / "RECORDS").read_text().split()
        jobs = [(directory, base, n) for n in names if (db, n) not in {("afdb","00735"), ("afdb","03665")}]
        with ThreadPoolExecutor(max_workers=5) as pool:
            list(pool.map(record, jobs))
