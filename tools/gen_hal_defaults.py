#!/usr/bin/env python3
"""Generate the "respond REQUEST_NOT_SUPPORTED" base classes for the AIDL
radio interfaces.

The generated classes exist only because every AIDL method is pure virtual in
the generated Bn* base.  Keeping them generated avoids hand-maintaining ~200
boilerplate overrides when the radio AIDL grows.

Usage:
    tools/gen_hal_defaults.py [--aidl-root DIR] [--out DIR]

--aidl-root defaults to $ANDROID_BUILD_TOP/hardware/interfaces/radio/aidl/android/hardware/radio
"""

import argparse
import os
import re
import sys

DOMAINS = [
    # (domain dir, interface, response, indication, C++ stem)
    ("modem", "IRadioModem", "IRadioModemResponse", "IRadioModemIndication", "RadioModem"),
    ("network", "IRadioNetwork", "IRadioNetworkResponse", "IRadioNetworkIndication", "RadioNetwork"),
    ("sim", "IRadioSim", "IRadioSimResponse", "IRadioSimIndication", "RadioSim"),
    ("voice", "IRadioVoice", "IRadioVoiceResponse", "IRadioVoiceIndication", "RadioVoice"),
    ("data", "IRadioData", "IRadioDataResponse", "IRadioDataIndication", "RadioData"),
    ("messaging", "IRadioMessaging", "IRadioMessagingResponse", "IRadioMessagingIndication", "RadioMessaging"),
    ("config", "IRadioConfig", "IRadioConfigResponse", "IRadioConfigIndication", "RadioConfig"),
]

BUILTINS = {
    "void": "void",
    "boolean": "bool",
    "byte": "int8_t",
    "char": "char16_t",
    "int": "int32_t",
    "long": "int64_t",
    "float": "float",
    "double": "double",
    "String": "::std::string",
}


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def split_top_level(text, sep=","):
    parts, depth, cur = [], 0, ""
    for ch in text:
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        if ch == sep and depth == 0:
            parts.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur.strip())
    return parts


class Symbols:
    def __init__(self, root):
        self.kind = {}
        for dirpath, _, files in os.walk(root):
            for fn in files:
                if not fn.endswith(".aidl"):
                    continue
                path = os.path.join(dirpath, fn)
                try:
                    text = open(path, encoding="utf-8").read()
                except OSError:
                    continue
                pkg = re.search(r"^\s*package\s+([\w.]+)\s*;", text, re.M)
                if not pkg:
                    continue
                pkg = pkg.group(1)
                for kind in ("parcelable", "enum", "union", "interface"):
                    for m in re.finditer(r"^\s*(?:@\w+(?:\([^)]*\))?\s+)*(?:oneway\s+)?" + kind + r"\s+(\w+)", text, re.M):
                        self.kind.setdefault(m.group(1), (kind, pkg))

    def package(self, name, current_pkg, imports):
        if name in imports:
            return imports[name]
        if name in self.kind:
            return self.kind[name][1]
        return current_pkg

    def is_enum(self, name):
        return name in self.kind and self.kind[name][0] == "enum"

    def is_interface(self, name):
        return name in self.kind and self.kind[name][0] == "interface"


def parse_imports(text):
    out = {}
    for m in re.finditer(r"^\s*import\s+([\w.]+)\s*;", text, re.M):
        fq = m.group(1)
        out[fq.rsplit(".", 1)[-1]] = fq.rsplit(".", 1)[0]
    return out


def cpp_ns(pkg):
    return "::" + "::".join(["aidl"] + pkg.split("."))


def qualify(name, current_pkg, imports, symbols):
    if name in BUILTINS:
        return BUILTINS[name]
    return cpp_ns(symbols.package(name, current_pkg, imports)) + "::" + name


def value_type(type_text, current_pkg, imports, symbols):
    """C++ value type (no const/reference) for an AIDL type."""
    t = type_text.strip()
    if t.startswith("@nullable"):
        t = t[len("@nullable"):].strip()
    if t.endswith("[]"):
        elem = t[:-2].strip()
        if elem == "byte":
            return "::std::vector<uint8_t>"
        return "::std::vector<" + value_type(elem, current_pkg, imports, symbols) + ">"
    m = re.match(r"List<(.+)>$", t, re.S)
    if m:
        return "::std::vector<" + value_type(m.group(1), current_pkg, imports, symbols) + ">"
    if t in BUILTINS:
        return BUILTINS[t]
    q = qualify(t, current_pkg, imports, symbols)
    if symbols.is_interface(t):
        return "::std::shared_ptr<" + q + ">"
    return q


def cpp_type(type_text, current_pkg, imports, symbols):
    t = type_text.strip()
    nullable = t.startswith("@nullable")
    if nullable:
        t = t[len("@nullable"):].strip()
    m = re.match(r"List<(.+)>$", t, re.S)
    base_name = m.group(1).strip() if m else t
    is_array = t.endswith("[]") or m is not None
    if is_array:
        elem = base_name[:-2] if t.endswith("[]") else base_name
        inner = "::std::vector<uint8_t>" if elem.strip() == "byte" else (
                "::std::vector<" + value_type(elem, current_pkg, imports, symbols) + ">")
        return "const ::std::optional<" + inner + ">&" if nullable else "const " + inner + "&"
    v = value_type(t, current_pkg, imports, symbols)
    if t == "String":
        return "const ::std::optional<::std::string>&" if nullable else "const ::std::string&"
    if t in BUILTINS or symbols.is_enum(t):
        return v
    if symbols.is_interface(t):
        return "const ::std::optional<" + v + ">&" if nullable else "const " + v + "&"
    return "const ::std::optional<" + v + ">&" if nullable else "const " + v + "&"


def parse_params(params_text, current_pkg, imports, symbols):
    params = []
    for raw in split_top_level(params_text):
        raw = raw.strip()
        if not raw:
            continue
        m = re.match(r"(?:(?:in|out|inout)\s+)?(?:@nullable\s+)?(.+?)\s+(\w+)$", raw, re.S)
        if not m:
            raise SystemExit("cannot parse parameter: %r" % raw)
        rest, name = m.group(1), m.group(2)
        # Rebuild "@nullable" if it was in the direction part.
        if "@nullable" in raw:
            rest = "@nullable " + rest
        params.append((cpp_type(rest, current_pkg, imports, symbols), name))
    return params


def parse_methods(path):
    text = strip_comments(open(path, encoding="utf-8").read())
    pkg = re.search(r"^\s*package\s+([\w.]+)\s*;", text, re.M).group(1)
    imports = parse_imports(text)
    methods = []
    prev = 0
    for m in re.finditer(r"\bvoid\s+(\w+)\s*\((.*?)\)\s*;", text, re.S):
        doc = text[prev:m.start()]
        prev = m.end()
        methods.append((m.group(1), m.group(2), pkg, imports, doc))
    return methods


def response_param_count(resp_path):
    counts = {}
    for name, params, _, _, _doc in parse_methods(resp_path):
        n = len(split_top_level(params))
        counts[name] = n - 1  # drop RadioResponseInfo
    return counts


def main():
    top = os.environ.get("ANDROID_BUILD_TOP", "")
    default_root = os.path.join(
        top, "hardware/interfaces/radio/aidl/android/hardware/radio")
    ap = argparse.ArgumentParser()
    ap.add_argument("--aidl-root", default=default_root)
    ap.add_argument("--out", default=os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "src/hal/generated"))
    args = ap.parse_args()

    root = args.aidl_root
    if not os.path.isdir(root):
        raise SystemExit("AIDL root not found: %s (set ANDROID_BUILD_TOP or --aidl-root)" % root)

    symbols = Symbols(root)
    os.makedirs(args.out, exist_ok=True)

    for domain, iface, resp, ind, stem in DOMAINS:
        req_path = os.path.join(root, domain, iface + ".aidl")
        resp_path = os.path.join(root, domain, resp + ".aidl")
        ind_path = os.path.join(root, domain, ind + ".aidl")
        methods = parse_methods(req_path)
        resp_counts = response_param_count(resp_path)
        resp_methods = set(resp_counts)
        ind_pkg = parse_methods(ind_path)[0][2]
        ind_fq = cpp_ns(ind_pkg) + "::" + ind
        resp_fq = cpp_ns(parse_methods(resp_path)[0][2]) + "::" + resp
        iface_fq = cpp_ns(parse_methods(req_path)[0][2]) + "::" + iface
        base_ns = cpp_ns(parse_methods(req_path)[0][2])

        decls, defs = [], []
        for name, params_text, pkg, imports, doc in methods:
            params = parse_params(params_text, pkg, imports, symbols)
            sig = ", ".join("%s %s" % (t, n) for t, n in params)
            decls.append("  ::ndk::ScopedAStatus %s(%s) override;" % (name, sig))

            if name == "setResponseFunctions":
                defs.append(
                    "::ndk::ScopedAStatus %s::%s(%s) {\n"
                    "  {\n"
                    "    std::lock_guard<std::mutex> lock(mResponseMutex);\n"
                    "    mResponse = %s;\n"
                    "    mIndication = %s;\n"
                    "  }\n"
                    "  onResponseFunctionsChanged();\n"
                    "  return ::ndk::ScopedAStatus::ok();\n"
                    "}" % (stem + "Defaults", name, sig, params[0][1], params[1][1]))
                continue
            if name == "responseAcknowledgement":
                defs.append(
                    "::ndk::ScopedAStatus %s::%s() {\n"
                    "  return ::ndk::ScopedAStatus::ok();\n"
                    "}" % (stem + "Defaults", name))
                continue

            # Find the response callback.  Javadoc is authoritative; the
            # naming convention is the fallback.
            rname = None
            doc_hits = re.findall(
                r"(?:Response function is|Response callback is)\s+[\w.]+\.(\w+)\(\)", doc)
            if doc_hits and doc_hits[-1] in resp_methods:
                rname = doc_hits[-1]
            elif name + "Response" in resp_methods:
                rname = name + "Response"
            else:
                aliases = {"hangup": "hangupConnectionResponse"}
                if aliases.get(name) in resp_methods:
                    rname = aliases[name]
            if rname:
                extra = ", {}" * resp_counts[rname]
                body = (
                    "  auto r = response();\n"
                    "  if (r) {\n"
                    "    r->%s(makeErrorInfo(%s, ::aidl::android::hardware::radio::RadioError::REQUEST_NOT_SUPPORTED)%s);\n"
                    "  }\n" % (rname, params[0][1] if params else "0", extra)
                )
            else:
                body = ""
            defs.append(
                "::ndk::ScopedAStatus %s::%s(%s) {\n%s"
                "  return ::ndk::ScopedAStatus::ok();\n"
                "}" % (stem + "Defaults", name, sig, body))

        header = """// Generated by tools/gen_hal_defaults.py. Do not edit.
#pragma once

#include <aidl/android/hardware/radio/%s/Bn%s.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "hal/RadioResponseUtil.h"

namespace quectel {
namespace radio {

// Base implementation: every unsupported request is answered with
// RadioError::REQUEST_NOT_SUPPORTED through the correct response callback.
class %sDefaults : public %s::Bn%s {
 public:
%s

 protected:
  std::shared_ptr<%s> response() const {
    std::lock_guard<std::mutex> lock(mResponseMutex);
    return mResponse;
  }
  std::shared_ptr<%s> indication() const {
    std::lock_guard<std::mutex> lock(mResponseMutex);
    return mIndication;
  }
  virtual void onResponseFunctionsChanged() {}

 private:
  mutable std::mutex mResponseMutex;
  std::shared_ptr<%s> mResponse;
  std::shared_ptr<%s> mIndication;
};

}  // namespace radio
}  // namespace quectel
""" % (domain, stem, stem, base_ns, stem,
       "\n".join(decls), resp_fq, ind_fq, resp_fq, ind_fq)

        source = """// Generated by tools/gen_hal_defaults.py. Do not edit.
#include "hal/generated/%sDefaults.h"

namespace quectel {
namespace radio {

%s

}  // namespace radio
}  // namespace quectel
""" % (stem, "\n\n".join(defs))

        with open(os.path.join(args.out, stem + "Defaults.h"), "w") as f:
            f.write(header)
        with open(os.path.join(args.out, stem + "Defaults.cpp"), "w") as f:
            f.write(source)
        print("generated", stem, len(methods), "methods")


if __name__ == "__main__":
    main()
