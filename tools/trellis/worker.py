"""Supervise the local inference process and its lifetime."""

from __future__ import annotations

import contextlib
import os
import signal
import subprocess
import time
from pathlib import Path


if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    class BasicLimits(ctypes.Structure):
        _fields_ = [
            ("PerProcessUserTimeLimit", ctypes.c_int64),
            ("PerJobUserTimeLimit", ctypes.c_int64),
            ("LimitFlags", wintypes.DWORD),
            ("MinimumWorkingSetSize", ctypes.c_size_t),
            ("MaximumWorkingSetSize", ctypes.c_size_t),
            ("ActiveProcessLimit", wintypes.DWORD),
            ("Affinity", ctypes.c_size_t),
            ("PriorityClass", wintypes.DWORD),
            ("SchedulingClass", wintypes.DWORD),
        ]

    class ExtendedLimits(ctypes.Structure):
        _fields_ = [
            ("BasicLimitInformation", BasicLimits),
            ("IoInfo", ctypes.c_uint64 * 6),
            ("ProcessMemoryLimit", ctypes.c_size_t),
            ("JobMemoryLimit", ctypes.c_size_t),
            ("PeakProcessMemoryUsed", ctypes.c_size_t),
            ("PeakJobMemoryUsed", ctypes.c_size_t),
        ]

    kernel = ctypes.WinDLL("kernel32.dll", use_last_error=True)

    def kernel_function(name, result, *arguments):
        operation = getattr(kernel, name)
        operation.restype = result
        operation.argtypes = arguments
        return operation

    create_job = kernel_function("CreateJobObjectW", wintypes.HANDLE, wintypes.LPVOID, wintypes.LPCWSTR)
    set_job = kernel_function("SetInformationJobObject", wintypes.BOOL, wintypes.HANDLE, ctypes.c_int,
                              wintypes.LPVOID, wintypes.DWORD)
    open_process = kernel_function("OpenProcess", wintypes.HANDLE, wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    assign_job = kernel_function("AssignProcessToJobObject", wintypes.BOOL, wintypes.HANDLE, wintypes.HANDLE)
    close_handle = kernel_function("CloseHandle", wintypes.BOOL, wintypes.HANDLE)

    @contextlib.contextmanager
    def windows_job():
        handle = create_job(None, None)
        if not handle:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            limits = ExtendedLimits()
            limits.BasicLimitInformation.LimitFlags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            if not set_job(handle, 9, ctypes.byref(limits), ctypes.sizeof(limits)):  # JobObjectExtendedLimitInformation
                raise ctypes.WinError(ctypes.get_last_error())
            yield handle
        finally:
            close_handle(handle)

    def attach_windows_process(handle, pid: int) -> None:
        # PROCESS_SET_QUOTA | PROCESS_TERMINATE, as required by AssignProcessToJobObject.
        access = open_process(0x0101, False, pid)
        if not access:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            if not assign_job(handle, access):
                raise ctypes.WinError(ctypes.get_last_error())
        finally:
            close_handle(access)


@contextlib.contextmanager
def launch(command: list[str], cwd: Path, stream):
    if os.name == "nt":
        with windows_job() as job:
            process = subprocess.Popen(
                command, cwd=cwd, stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            try:
                attach_windows_process(job, process.pid)
                yield process
            finally:
                # Kill the leader and reap it before releasing the job and its
                # descendants. Assignment failure also takes this path.
                if process.poll() is None:
                    process.kill()
                process.wait()
    else:
        process = subprocess.Popen(
            command, cwd=cwd, stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT,
            start_new_session=True,
        )
        try:
            yield process
        finally:
            with contextlib.suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)
            process.wait()


def run_worker(command: list[str], cwd: Path, log: Path, cancel: Path, timeout: int) -> tuple[str, str | None]:
    deadline = time.monotonic() + timeout
    with log.open("wb") as stream, launch(command, cwd, stream) as process:
        while True:
            if cancel.is_file():
                return "cancelled", None
            code = process.poll()
            if code is not None:
                if code == 0:
                    return "succeeded", None
                return "failed", f"trellis-cli exited with code {code}; see worker.log"
            if time.monotonic() >= deadline:
                return "timed_out", "trellis-cli exceeded its deadline; see worker.log"
            time.sleep(0.1)
