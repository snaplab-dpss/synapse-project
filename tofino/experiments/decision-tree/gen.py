#!/usr/bin/env python3

# Generates the toy programs of this experiment: three ways of evaluating one decision tree over
# seven features (widths of the widest tree we have) in match-action tables. See README.md.

WIDTHS = [16, 8, 16, 16, 16, 32, 32]
LEAVES = 512  # the largest tree has 398 leaves
DEPTH = 9

SKELETON = """#include <core.p4>
#include <t2na.p4>

header ethernet_h {{ bit<48> dst; bit<48> src; bit<16> type; }}
header features_h {{
{fields}
  bit<8> prediction;
}}
struct headers_t {{ ethernet_h ethernet; features_h f; }}
struct metadata_t {{
{metadata}
}}

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {{
  state start {{
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.f);
    transition accept;
  }}
}}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {{
{body}
  apply {{
{apply}
    ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
    ig_tm_md.bypass_egress = 1;
  }}
}}

control IngressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t md, in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md) {{
  apply {{ pkt.emit(hdr); }}
}}

parser EgressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out egress_intrinsic_metadata_t eg_intr_md) {{
  state start {{ pkt.extract(eg_intr_md); transition accept; }}
}}
control Egress(inout headers_t hdr, inout metadata_t md, in egress_intrinsic_metadata_t eg_intr_md, in egress_intrinsic_metadata_from_parser_t eg_prsr_md,
               inout egress_intrinsic_metadata_for_deparser_t eg_dprsr_md, inout egress_intrinsic_metadata_for_output_port_t eg_oport_md) {{
  apply {{}}
}}
control EgressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t md, in egress_intrinsic_metadata_for_deparser_t eg_dprsr_md) {{
  apply {{ pkt.emit(hdr); }}
}}

Pipeline(IngressParser(), Ingress(), IngressDeparser(), EgressParser(), Egress(), EgressDeparser()) pipe;
Switch(pipe) main;
"""

FIELDS = "\n".join(f"  bit<{w}> f{i};" for i, w in enumerate(WIDTHS))


def program(metadata: str, body: str, apply: str) -> str:
    return SKELETON.format(fields=FIELDS, metadata=metadata or "  bit<8> unused;", body=body, apply=apply)


def predict_action() -> str:
    return "  action predict(bit<8> value) { hdr.f.prediction = value; }\n"


# A feature too wide for a range match (more than 20 bits) is first turned into the number of the
# interval it falls in, by a table that matches it as ternary prefixes.
RANGE_MATCH_MAX_BITS = 20
INTERVAL_BITS = 8


def narrowed(body: str, apply: str, metadata: str):
    keys = []
    for i, w in enumerate(WIDTHS):
        if w <= RANGE_MATCH_MAX_BITS:
            keys.append(f"hdr.f.f{i}")
            continue
        metadata += f"  bit<{INTERVAL_BITS}> c{i};\n"
        body += f"  action code{i}(bit<{INTERVAL_BITS}> code) {{ md.c{i} = code; }}\n"
        body += f"  table feature{i} {{\n    key = {{ hdr.f.f{i}: ternary; }}\n    actions = {{ code{i}; }}\n    size = 1024;\n  }}\n"
        apply += f"    feature{i}.apply();\n"
        keys.append(f"md.c{i}")
    return keys, body, apply, metadata


# One entry per leaf: every feature is matched as a range.
def range_match(narrow: bool) -> str:
    body, apply, metadata = predict_action(), "", ""
    keys = [f"hdr.f.f{i}" for i in range(len(WIDTHS))]
    if narrow:
        keys, body, apply, metadata = narrowed(body, apply, metadata)
    key_lines = "\n".join(f"      {k}: range;" for k in keys)
    body += f"  table tree {{\n    key = {{\n{key_lines}\n    }}\n    actions = {{ predict; }}\n    size = {LEAVES};\n  }}\n"
    return program(metadata, body, apply + "    tree.apply();")


# Each feature is first turned into a code that says which of its intervals it falls in, then one
# entry per leaf matches the seven codes. The expert's codes have one bit per threshold of the
# feature (so an interval of the leaf is one ternary pattern) and a feature is matched as ternary
# prefixes; the compact alternative numbers the intervals and matches the numbers as ranges.
def codes(code_width: int, tree_kind: str) -> str:
    metadata = "\n".join(f"  bit<{code_width}> c{i};" for i in range(len(WIDTHS)))
    body = predict_action()
    apply = ""
    for i in range(len(WIDTHS)):
        body += f"  action code{i}(bit<{code_width}> code) {{ md.c{i} = code; }}\n"
        body += f"  table feature{i} {{\n    key = {{ hdr.f.f{i}: ternary; }}\n    actions = {{ code{i}; }}\n    size = 1024;\n  }}\n"
        apply += f"    feature{i}.apply();\n"
    keys = "\n".join(f"      md.c{i}: {tree_kind};" for i in range(len(WIDTHS)))
    body += f"  table tree {{\n    key = {{\n{keys}\n    }}\n    actions = {{ predict; }}\n    size = {LEAVES};\n  }}\n"
    return program(metadata, body, apply + "    tree.apply();")


# One table per level: (node, feature ranges) -> next node. An entry constrains one feature.
def walk() -> str:
    body, apply, metadata = predict_action(), "", "  bit<16> node;\n"
    keys, body, apply, metadata = narrowed(body, apply, metadata)
    key_lines = "\n".join(f"      {k}: range;" for k in keys)
    for level in range(DEPTH):
        body += f"  action next{level}(bit<16> node) {{ md.node = node; }}\n"
        body += f"  table level{level} {{\n    key = {{\n      md.node: exact;\n{key_lines}\n    }}\n    actions = {{ next{level}; }}\n    size = {min(2 ** (level + 1), LEAVES)};\n  }}\n"
        apply += f"    level{level}.apply();\n"
    body += f"  table leaf {{\n    key = {{ md.node: exact; }}\n    actions = {{ predict; }}\n    size = {LEAVES};\n  }}\n"
    return program(metadata, body, apply + "    leaf.apply();")


if __name__ == "__main__":
    open("range_match_wide.p4", "w").write(range_match(narrow=False))
    open("range_match.p4", "w").write(range_match(narrow=True))
    open("codes_one_bit_per_threshold_80.p4", "w").write(codes(80, "ternary"))
    open("codes_one_bit_per_threshold_72.p4", "w").write(codes(72, "ternary"))
    open("codes_interval_number.p4", "w").write(codes(INTERVAL_BITS, "range"))
    open("walk.p4", "w").write(walk())
