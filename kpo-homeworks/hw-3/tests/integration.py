import argparse
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request
import uuid


GOOD_SOURCE = b"int main() { return 0; }\n"
HTTP = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def request(port, method, path, body=None, headers=None):
    actual_headers = dict(headers or {})
    if isinstance(body, dict):
        body = json.dumps(body).encode()
        actual_headers["Content-Type"] = "application/json"
    call = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}", data=body,
        headers=actual_headers, method=method,
    )
    try:
        response = HTTP.open(call, timeout=12)
    except urllib.error.HTTPError as error:
        response = error
    with response:
        content = response.read()
        if "application/json" in response.headers.get("Content-Type", ""):
            content = json.loads(content)
        return response.status, content


def multipart(student, assignment, filename, content):
    boundary = "vyshbuild-" + uuid.uuid4().hex
    pieces = []
    for name, value in [("student_id", student), ("assignment_id", assignment)]:
        pieces.append(
            f'--{boundary}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n'
            f'{value}\r\n'.encode()
        )
    pieces.append(
        f'--{boundary}\r\nContent-Disposition: form-data; name="file"; '
        f'filename="{filename}"\r\nContent-Type: application/octet-stream\r\n\r\n'.encode()
    )
    pieces.append(content)
    pieces.append(f"\r\n--{boundary}--\r\n".encode())
    return b"".join(pieces), {"Content-Type": f"multipart/form-data; boundary={boundary}"}


class System:
    def __init__(self, directory, build_directory):
        self.directory = directory
        self.build_directory = build_directory
        self.processes = {}
        reservations = []
        try:
            for name in ["store", "analysis", "gateway"]:
                reservation = socket.socket()
                reservation.bind(("127.0.0.1", 0))
                reservations.append(reservation)
                setattr(self, name + "_port", reservation.getsockname()[1])
        finally:
            for reservation in reservations:
                reservation.close()

    def start(self, name):
        environment = dict(os.environ)
        environment["PORT"] = str(getattr(self, name + "_port"))
        environment["DB_PATH"] = str(self.directory / (name + ".db"))
        environment["STORAGE_PATH"] = str(self.directory / "artifacts")
        environment["STORE_URL"] = f"http://127.0.0.1:{self.store_port}"
        environment["ANALYSIS_URL"] = f"http://127.0.0.1:{self.analysis_port}"
        with (self.directory / (name + ".log")).open("ab") as output:
            process = subprocess.Popen(
                [str(self.build_directory / name)], env=environment,
                cwd=self.directory, stdout=output, stderr=subprocess.STDOUT,
            )
        self.processes[name] = process
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise AssertionError(f"{name} exited with code {process.returncode}")
            try:
                status, _ = request(getattr(self, name + "_port"), "GET", "/health")
                if status == 200:
                    return
            except (OSError, urllib.error.URLError):
                pass
            time.sleep(0.05)
        raise AssertionError(f"{name} did not become ready")

    def stop(self, name):
        process = self.processes.pop(name, None)
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)

    def close(self):
        for name in ["gateway", "analysis", "store"]:
            self.stop(name)

    def logs(self):
        for name in ["store", "analysis", "gateway"]:
            path = self.directory / (name + ".log")
            if path.exists():
                print(f"--- {name} ---", flush=True)
                print(path.read_text(errors="replace"), flush=True)

    def api(self, method, path, body=None, headers=None):
        return request(self.gateway_port, method, path, body, headers)

    def upload(self, student, assignment, filename, content, direct_store=False):
        body, headers = multipart(student, assignment, filename, content)
        port = self.store_port if direct_store else self.gateway_port
        path = "/artifacts" if direct_store else "/submissions"
        return request(port, "POST", path, body, headers)


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def scenario(system):
    status, good = system.upload("student-1", "hw-1", "main.cpp", GOOD_SOURCE)
    check(status == 201, f"Successful upload returned {status}: {good}")
    artifact_id = good["artifact"]["id"]
    check(good["submission_id"] == artifact_id, "Submission and artifact identifiers differ")
    check(good["report"]["status"] == "PASSED", "Valid source did not pass")
    check(good["report"]["success"] is True, "Successful report has a false flag")
    check(good["report"]["artifact_id"] == artifact_id, "Report refers to another artifact")
    status, saved_report = system.api("GET", f"/reports/{artifact_id}")
    check(status == 200 and saved_report == good["report"], "Report was not saved")
    print("[OK] Upload, synchronous analysis and saved report", flush=True)

    for filename, content in [("bad.cpp", b"int helper() { return 1; }"), ("empty.cpp", b"")]:
        status, response = system.upload("student-2", "hw-1", filename, content)
        check(status == 201, f"Failed build was not recorded: {status}, {response}")
        check(response["report"]["status"] == "FAILED", "Invalid source unexpectedly passed")
        check(response["report"]["success"] is False, "Failed report has a true flag")
    status, other = system.upload("student-3", "hw-2", "main.cpp", GOOD_SOURCE)
    check(status == 201 and other["report"]["success"] is True, "Other assignment upload failed")
    status, summary = system.api("GET", "/assignments/hw-1/reports")
    check(status == 200, "Assignment reports are unavailable")
    check(summary["summary"] == {"total": 3, "passed": 1, "failed": 2}, "Assignment summary is incorrect")
    check(len(summary["reports"]) == 3, "Reports from another assignment leaked into the result")
    print("[OK] Failed builds, empty source and assignment summaries", flush=True)

    status, metadata = system.api("GET", f"/artifacts/{artifact_id}")
    check(status == 200 and metadata == good["artifact"], "Artifact metadata changed")
    status, source = system.api("GET", f"/artifacts/{artifact_id}/file")
    check(status == 200 and source == GOOD_SOURCE, "Downloaded artifact bytes differ")
    status, escaped = system.upload("student-html", "hw-html", "x<em>.cpp", GOOD_SOURCE)
    check(status == 201, "Filename for HTML escaping test was rejected")
    status, html = system.api("GET", "/reports/" + escaped["submission_id"] + "/view")
    check(status == 200 and isinstance(html, bytes), "HTML report is unavailable")
    check(b"x&lt;em&gt;.cpp" in html and b"x<em>.cpp" not in html, "HTML report did not escape the filename")
    print("[OK] Artifact download and escaped HTML report", flush=True)

    status, _ = system.upload("invalid id", "hw-1", "main.cpp", GOOD_SOURCE)
    check(status == 400, "Invalid student identifier was accepted")
    status, _ = system.upload("student", "bad assignment", "main.cpp", GOOD_SOURCE)
    check(status == 400, "Invalid assignment identifier was accepted")
    status, _ = system.api("POST", "/submissions", {})
    check(status == 400, "Missing multipart file was accepted")
    status, _ = system.api("GET", "/reports/" + "0" * 32)
    check(status == 404, "Missing report did not produce 404")
    status, _ = system.api("GET", "/artifacts/not-an-id")
    check(status in (400, 404), "Malformed artifact ID was not rejected")
    status, _ = system.upload("student", "hw-1", "large.cpp", b"x" * (1024 * 1024 + 128 * 1024))
    check(status == 413, "Oversized upload was not rejected with 413")
    print("[OK] Validation, missing reports and upload size limit", flush=True)

    system.stop("analysis")
    started = time.monotonic()
    status, delayed = system.upload("student-retry", "hw-retry", "main.cpp", GOOD_SOURCE)
    check(status == 503 and time.monotonic() - started < 10, "Analysis outage did not return a bounded 503")
    check(delayed.get("stored") is True, "Partial success was not reported")
    delayed_id = delayed["artifact_id"]
    check(delayed["retry_url"] == f"/submissions/{delayed_id}/analyze", "Retry URL is incorrect")
    status, content = system.api("GET", f"/artifacts/{delayed_id}/file")
    check(status == 200 and content == GOOD_SOURCE, "Artifact was lost during analysis outage")
    status, _ = system.api("POST", delayed["retry_url"])
    check(status == 503, "Retry while analysis is down did not return 503")
    system.start("analysis")
    status, recovered = system.api("POST", delayed["retry_url"])
    check(status == 200, f"Retry failed after analysis recovery: {status}, {recovered}")
    actual_report = recovered.get("report", recovered)
    check(actual_report["id"] == delayed_id and actual_report["success"] is True, "Retry created the wrong report")
    status, duplicate = system.api("POST", delayed["retry_url"])
    check(status == 200 and duplicate == recovered, "Repeated retry was not idempotent")
    status, retry_summary = system.api("GET", "/assignments/hw-retry/reports")
    check(status == 200 and retry_summary["summary"]["total"] == 1, "Retry created duplicate submissions")
    print("[OK] Analysis outage preserves the artifact and retry is idempotent", flush=True)

    status, direct = system.upload("student-store", "hw-store", "main.cpp", GOOD_SOURCE, direct_store=True)
    check(status == 201, "Direct store upload failed")
    direct_id = direct.get("artifact", direct)["id"]
    system.stop("store")
    started = time.monotonic()
    status, error = system.upload("student", "hw-1", "main.cpp", GOOD_SOURCE)
    check(status == 503 and isinstance(error, dict) and "error" in error, "Store outage did not produce a clear 503")
    check(time.monotonic() - started < 10, "Gateway waited too long for the store")
    status, error = request(system.analysis_port, "POST", "/reports", {"artifact_id": direct_id})
    check(status == 503 and isinstance(error, dict) and "error" in error, "Analysis could not report store unavailability")
    status, _ = system.api("GET", f"/artifacts/{artifact_id}/file")
    check(status == 503, "Unavailable artifact storage was not reported")
    system.start("store")
    status, content = system.api("GET", f"/artifacts/{artifact_id}/file")
    check(status == 200 and content == GOOD_SOURCE, "Store restart lost the artifact")
    print("[OK] Store outage is visible through both gateway and analysis", flush=True)

    system.close()
    for name in ["store", "analysis", "gateway"]:
        system.start(name)
    status, persisted = system.api("GET", f"/reports/{artifact_id}")
    check(status == 200 and persisted == saved_report, "Report did not survive a full restart")
    status, content = system.api("GET", f"/artifacts/{artifact_id}/file")
    check(status == 200 and content == GOOD_SOURCE, "File did not survive a full restart")
    status, persisted_summary = system.api("GET", "/assignments/hw-1/reports")
    check(status == 200 and persisted_summary == summary, "Assignment summary changed after restart")
    print("[OK] All services restart with persistent artifacts and reports", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", default="build")
    arguments = parser.parse_args()
    build_directory = Path(arguments.build_dir).resolve()
    for binary in ["store", "analysis", "gateway"]:
        if not (build_directory / binary).is_file():
            parser.error(f"Missing executable: {build_directory / binary}")
    with tempfile.TemporaryDirectory(prefix="vyshbuild-integration-") as temporary:
        system = System(Path(temporary), build_directory)
        try:
            for name in ["store", "analysis", "gateway"]:
                system.start(name)
            scenario(system)
            print("Integration checks passed", flush=True)
        except BaseException:
            system.logs()
            raise
        finally:
            system.close()


if __name__ == "__main__":
    main()
