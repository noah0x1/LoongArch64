import ctypes
import os
import platform

import binaryninja
from binaryninja import _binaryninjacore as core
from binaryninja.log import log_error, log_info

ARCH_NAME = 'LoongArch64'
REPO_URL = 'https://github.com/noah0x1/LoongArch64'
ISSUES_URL = REPO_URL + '/issues'
_lib = None


def _already_registered():
    try:
        binaryninja.Architecture[ARCH_NAME]
        return True
    except KeyError:
        return False


def _load():
    global _lib
    here = os.path.dirname(os.path.abspath(__file__))
    if platform.system() == 'Darwin':
        native, lib_name = os.path.join(here, 'macos', 'native'), 'libarch_la64.dylib'
    elif platform.system() == 'Linux' and platform.machine() == 'x86_64':
        native, lib_name = os.path.join(here, 'native'), 'libarch_la64.so'
    else:
        log_error('%s: the native plugin only supports Linux x86-64 and macOS. If you use one of them and still get this error, please open an issue: %s' % (ARCH_NAME, ISSUES_URL))
        return
    if _already_registered():
        log_info('%s: architecture already registered, the bundled native plugin is not loaded. If you did not install another LoongArch64 plugin, please open an issue: %s' % (ARCH_NAME, ISSUES_URL))
        return
    abi = core.BNGetCurrentCoreABIVersion()
    path = os.path.join(native, 'abi%d' % abi, lib_name)
    if not os.path.isfile(path):
        log_error('%s: no prebuilt native plugin for core ABI %d, build it from source. If that does not help, please open an issue: %s' % (ARCH_NAME, abi, ISSUES_URL))
        return
    try:
        lib = ctypes.CDLL(path)
    except OSError as e:
        log_error('%s: could not load %s: %s. If this keeps happening, please open an issue: %s' % (ARCH_NAME, path, e, ISSUES_URL))
        return
    lib.CorePluginABIVersion.restype = ctypes.c_uint32
    lib.CorePluginInit.restype = ctypes.c_bool
    if lib.CorePluginABIVersion() != abi:
        log_error('%s: %s was built for a different core ABI. You can build it yourself, see the installation section: %s' % (ARCH_NAME, path, REPO_URL))
        return
    if not lib.CorePluginInit():
        log_error('%s: native plugin initialization failed. If this keeps happening, please open an issue: %s' % (ARCH_NAME, ISSUES_URL))
        return
    _lib = lib


_load()

if platform.system() == 'Darwin' and binaryninja.core_ui_enabled():
    try:
        from .macos import panel
        panel.register()
    except Exception as e:
        log_error('%s: the settings panel could not be loaded, everything else still works: %s' % (ARCH_NAME, e))
