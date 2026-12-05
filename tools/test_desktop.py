"""在独立的 Windows 桌面运行图形测试。用法：python tools/test_desktop.py 程序 [参数 ...]。"""

import ctypes
from ctypes import wintypes as win
from contextlib import ExitStack
import msvcrt
import os
import shutil
import subprocess
import sys
import uuid


class StartupInfo(ctypes.Structure):
    _fields_ = [
        ("cb", win.DWORD), ("lpReserved", win.LPWSTR), ("lpDesktop", win.LPWSTR),
        ("lpTitle", win.LPWSTR), ("dwX", win.DWORD), ("dwY", win.DWORD),
        ("dwXSize", win.DWORD), ("dwYSize", win.DWORD), ("dwXCountChars", win.DWORD),
        ("dwYCountChars", win.DWORD), ("dwFillAttribute", win.DWORD), ("dwFlags", win.DWORD),
        ("wShowWindow", win.WORD), ("cbReserved2", win.WORD), ("lpReserved2", win.LPVOID),
        ("hStdInput", win.HANDLE), ("hStdOutput", win.HANDLE), ("hStdError", win.HANDLE),
    ]


class ProcessInfo(ctypes.Structure):
    _fields_ = [("process", win.HANDLE), ("thread", win.HANDLE),
                ("process_id", win.DWORD), ("thread_id", win.DWORD)]


class SecurityAttributes(ctypes.Structure):
    _fields_ = [("length", win.DWORD), ("descriptor", win.LPVOID), ("inherit", win.BOOL)]


def api(library, name, result, *arguments):
    fn = getattr(library, name)
    fn.restype = result
    fn.argtypes = arguments
    return fn


def checked(value):
    if not value:
        raise ctypes.WinError(ctypes.get_last_error())
    return value


def run(arguments):
    executable = shutil.which(arguments[0])
    if not executable:
        raise FileNotFoundError(arguments[0])

    user = ctypes.WinDLL("user32", use_last_error=True)
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    create_desktop = api(user, "CreateDesktopW", win.HANDLE, win.LPCWSTR, win.LPCWSTR,
                         win.LPVOID, win.DWORD, win.DWORD, ctypes.POINTER(SecurityAttributes))
    close_desktop = api(user, "CloseDesktop", win.BOOL, win.HANDLE)
    create_process = api(kernel, "CreateProcessW", win.BOOL, win.LPCWSTR, win.LPWSTR,
                         win.LPVOID, win.LPVOID, win.BOOL, win.DWORD, win.LPVOID, win.LPCWSTR,
                         ctypes.POINTER(StartupInfo), ctypes.POINTER(ProcessInfo))
    close_handle = api(kernel, "CloseHandle", win.BOOL, win.HANDLE)
    wait = api(kernel, "WaitForSingleObject", win.DWORD, win.HANDLE, win.DWORD)
    exit_code = api(kernel, "GetExitCodeProcess", win.BOOL, win.HANDLE, ctypes.POINTER(win.DWORD))

    with ExitStack() as resources:
        name = "DazFastViewer-test-" + uuid.uuid4().hex
        # 只申请窗口、菜单、枚举和对象读写权限，测试启动器无需桌面切换权限。
        security = SecurityAttributes(ctypes.sizeof(SecurityAttributes), None, True)
        desktop = checked(create_desktop(name, None, None, 0, 0x00C7, ctypes.byref(security)))
        resources.callback(close_desktop, desktop)
        source = resources.enter_context(open(os.devnull, "rb"))
        read_fd, write_fd = os.pipe()
        output = resources.enter_context(os.fdopen(read_fd, "rb", buffering=0))
        child_output = resources.enter_context(os.fdopen(write_fd, "wb", buffering=0))
        info = StartupInfo()
        info.cb = ctypes.sizeof(info)
        info.lpDesktop = name
        info.dwFlags = subprocess.STARTF_USESTDHANDLES
        info.hStdInput = msvcrt.get_osfhandle(source.fileno())
        info.hStdOutput = info.hStdError = msvcrt.get_osfhandle(child_output.fileno())
        os.set_handle_inheritable(info.hStdInput, True)
        os.set_handle_inheritable(info.hStdOutput, True)
        child = ProcessInfo()
        line = ctypes.create_unicode_buffer(subprocess.list2cmdline(arguments))
        checked(create_process(executable, line, None, None, True, subprocess.CREATE_NO_WINDOW,
                               None, None, ctypes.byref(info), ctypes.byref(child)))
        resources.callback(close_handle, child.process)
        close_handle(child.thread)
        child_output.close()
        print(f"{name} | PID {child.process_id}", flush=True)
        while chunk := output.read(65536):
            sys.stdout.buffer.write(chunk)
            sys.stdout.buffer.flush()
        if wait(child.process, 0xFFFFFFFF) != 0:
            raise ctypes.WinError(ctypes.get_last_error())
        code = win.DWORD()
        checked(exit_code(child.process, ctypes.byref(code)))
        return code.value


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sys.exit(run(sys.argv[1:]))
