# Copyright 2026 the IVX authors. GPL-3.0-or-later.
"""A library of the machine's own, by pkg-config: its include folders linked in, its libraries by name. Nothing is
fetched. A module that is missing ends the build with its name."""

def _host_pkg_impl(rctx):
    pc = rctx.which("pkg-config")
    if not pc:
        fail("host_pkg: pkg-config is not on this machine")
    cflags = rctx.execute([pc, "--cflags-only-I"] + rctx.attr.modules)
    libs = rctx.execute([pc, "--libs"] + rctx.attr.modules)
    if cflags.return_code or libs.return_code:
        fail("host_pkg: " + cflags.stderr + libs.stderr)
    includes = []
    for i, flag in enumerate([f for f in cflags.stdout.strip().split(" ") if f]):
        d = flag[2:]
        if d in ("/usr/include", "/usr/include/x86_64-linux-gnu") or not rctx.path(d).exists:
            continue
        link = "inc%d" % i
        rctx.symlink(d, link)
        includes.append(link)
    rctx.file("BUILD.bazel", """load("@rules_cc//cc:defs.bzl", "cc_library")

cc_library(
    name = "{name}",
    hdrs = glob([{globs}], allow_empty = True),
    includes = {includes},
    linkopts = {linkopts},
    visibility = ["//visibility:public"],
)
""".format(
        name = rctx.attr.name.split("+")[-1],
        globs = ", ".join(['"%s/**/*.h"' % i for i in includes]),
        includes = repr(includes),
        linkopts = repr([f for f in libs.stdout.strip().split(" ") if f.startswith("-l") or f == "-pthread"]),
    ))

host_pkg = repository_rule(
    implementation = _host_pkg_impl,
    attrs = {"modules": attr.string_list(mandatory = True)},
    local = True,
)
