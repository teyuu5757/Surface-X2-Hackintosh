#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build-time Surface specialization of a private SnapMetal host capture tree."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import struct
import subprocess as sp
import tempfile


def specialize(p):
    def change(f, x, y, count=1):
        s = (p/f).read_text()
        if s.count(x) != count:
            raise ValueError(f"{f}: expected {count} occurrences of {x!r}")
        (p/f).write_text(s.replace(x, y))
    # Only the Mac recorder loads this bundle. It links the local arm64 LLVM build.
    change("build.sh", "-arch arm64e", "-arch arm64", 2)
    for reg in ("pc", "lr"):
        read = f"(void *)arm_thread_state64_get_{reg}(state)"
        change("AdrenoMetal/AdrenoCommandBuffer.m", f"__builtin_ptrauth_strip({read}, 0)", read)
    tbd = "AdrenoMetal/IOGPU.tbd"
    change(tbd, "arm64e-", "arm64-", (p/tbd).read_text().count("arm64e-"))
    change("AdrenoMetal/AdrenoShader.m", "p_air2ir3_compiler_create(0,", "p_air2ir3_compiler_create(0x44070031,")
    for f in ("AdrenoMTLDevice", "AdrenoDrawCommands/Compute", "AdrenoDrawCommands/ProgramExports"):
        name = f"AdrenoMetal/{f}.m"
        change(name, "0x44070041", "0x44070031")
        change(name, "X2-90", "X2-85", (p/name).read_text().count("X2-90"))
    change("AdrenoMetal/AdrenoDrawCommands/SharedPassState.m",
           "numCCU = 8, gmem = 21ull * 1024 * 1024", "numCCU = 6, gmem = 3ull * 5376 * 1024")
    # Exactly representable vertices, no pixel centre on a triangle edge.
    change("harness/native-texture.m", "float2(-0.8,-0.8),float2(0.8,-0.8),float2(0,0.8)",
           "float2(-0.75,-0.75),float2(0.75,-0.75),float2(0,0.75)")

SNAP = "940eeb95ba637528dc45ba098e6b8091163dd489"
METAL = "8fe64cb8599dcb37e6d922eb9204477d60a7c719"
SHA = {
    "commands.bin": "49fbddb22e8e8b4f5e21cc58fbcebddd8df074584f70baf8dd8d47b1f5d2912e",
    "vs.code.bin": "33716b69f20e6c40cf9e8523717ab8ccb27c91898149c171ca71c11d32cd27c0",
    "fs.code.bin": "fa3847fd3b8f727dac758454cc4871f625e39d2fbdc4d51f5cf549afb66b2fd7",
}
SOURCE = "fb4cd71544e95a9cd88d8b4ac72f0b88656eccd5e5fd1e5c409cf3b100b975de"
COMPILER = "air2ir3-src-c71fa46e25e1caa3+mesa-bbeb2dca9fee-pe0b0adbf-ode7e7757+llvm-22.1.8"


def require(ok, where):
    if not ok:
        raise ValueError("Unexpected SnapMetal " + where)


def reference(x, y):
    # 64 x 64 viewport, doubled centre coordinates. No edge ties.
    return 0xffff4020 if 8 <= y < 56 and 2*abs(2*x-63) < 2*y-15 else 0xff4080bf


def pack(root, validator):
    snap = root / "snap"
    for name, status in (("golden", "HOST_METAL_GOLDEN_RENDERED"),
                         ("snap", "NATIVE_DRAW_COMMIT_CAPTURED_NOT_SUBMITTED")):
        report = json.loads((root / (name + ".json")).read_text())
        require(report["stage"] == "finished" and report["status"] == status and
                hashlib.sha256(report["metal_source"].encode()).hexdigest() == SOURCE, name)
    require(report["device_class"] == "AdrenoMTLDevice" and report["commit"]["reached_native_commit"]
            and report["ib_abi_simulated"] and not report["gpu_submission"], "recorder")
    golden = (root / "golden/golden.bgra").read_bytes()
    require(golden == struct.pack("<4096I", *(reference(i % 64, i // 64) for i in range(4096))),
            "Mac reference image")
    blobs = {}
    for name, digest in SHA.items():
        blobs[name] = (snap / name).read_bytes()
        require(hashlib.sha256(blobs[name]).hexdigest() == digest, name)
    for name, stage in (("vertex", "vs"), ("fragment", "fs")):
        shader = json.loads((snap / (name + ".program.json")).read_text())
        meta = shader["sidecar"]
        code = bytes.fromhex(shader["code_hex"])
        require(shader["type"] == stage.upper() and not shader["pvtmem_size"] and
                meta["abi_version"] == 6 and meta["chip_id"] == "0x44070031" and
                meta["compiler_id"] == COMPILER and blobs[stage+".code.bin"].startswith(code)
                and len(code) == report["shader_bytes"][name], name)
    stream = blobs["commands.bin"]
    require(stream[-8:] == struct.pack("<II", 0x1000, 8), "commit fence")
    packet = sp.run([validator], input=stream, stdout=sp.PIPE, check=True).stdout
    require(len(packet) == (1080 + 35)*4, "IB length")
    return packet + blobs["vs.code.bin"] + blobs["fs.code.bin"]


def checkout(repo, rev, root, *paths):
    require(sp.check_output(["git", "-C", repo, "rev-parse", "HEAD"], text=True).strip() == rev,
            "revision " + repo.name)
    data = sp.check_output(["git", "-C", repo, "archive", rev, *paths])
    sp.run(["tar", "-xf", "-", "-C", root], input=data, check=True)


AIR = "55865cc84c1523d48fa469fff693c2164bf9c1b9"
MESA = "bbeb2dca9feed6ac88d71234a9dc5ae8aeed4275"


def build_air(args, root):
    """Compile in an isolated source tree. Both original checkouts stay clean."""
    air = root / "air"
    air.mkdir()
    checkout(args.air, AIR, air)
    llvm = root / "llvm"
    llvm.symlink_to(args.llvm.resolve(), target_is_directory=True)
    require(sp.check_output([llvm/"bin/llvm-config", "--version"], text=True).strip() == "22.1.8", "LLVM")
    # Use a local clone to keep the four upstream Mesa patches private.
    mesa = air / "third_party/mesa"
    sp.run(["git", "clone", "--quiet", "--local", "--no-checkout", args.mesa, mesa], check=True)
    sp.run(["git", "-C", mesa, "checkout", "--quiet", "--detach", MESA], check=True)
    tools = air / "tools"
    opts = tools / "mesa-options.txt"
    minimal = {"gallium-drivers": "", "opengl": "false", "llvm": "disabled"}
    lines = []
    for line in opts.read_text().splitlines():
        key = line.partition("=")[0]
        lines.append(key+"="+minimal[key] if key in minimal else line)
    opts.write_text("\n".join(lines)+"\n")
    env = dict(os.environ, CC="/usr/bin/clang", CXX="/usr/bin/clang++")
    sp.run(["/bin/zsh", tools/"mesa-setup.sh"], env=env, check=True)
    targets = (tools/"mesa-ninja.sh").read_text().split("TARGETS=(", 1)[1].split(")", 1)[0].split()
    sp.run(["ninja", "-j8", *(t for t in targets if not t.startswith(("src/gallium/", "src/compiler/spirv/")))],
           cwd=air/"build/mesa", env=env, check=True)
    # Keep the upstream definitions, library order and compiler identity.
    # No llvmpipe runtime, CLI, installed plug-in or global LLVM changes.
    original = (air / "src/build.sh").read_text()
    script = original[:original.index("rm -f $OUT/libair2ir3.a")]
    script = script.replace("/opt/homebrew/opt/llvm", str(llvm))
    script = "\n".join("LLVMFLAGS=(-I$LLVM/include -stdlib=libc++)"
                       if line.startswith("LLVMFLAGS=") else line for line in script.splitlines()) + "\n"
    script = script.replace("LLVMLIBS=($(",
                            "LLVMLIBS=(-L/opt/homebrew/opt/zstd/lib -L$LLVM/lib $(")
    script = script.replace("llvm-config --ldflags", "llvm-config --link-static")
    identity = tools / "compiler_id.py"
    identity.write_text(identity.read_text().replace("/opt/homebrew/opt/llvm", str(llvm)))
    script += r"""
clang++ -dynamiclib -o $OUT/libAdrenoCompiler.dylib $OUT/air2ir3_lib.o $OUT/a8xx_sampler.o \
  $IR3LIBS $BASELIBS $LLVMLIBS -Wl,-exported_symbol,_air2ir3_\* \
  -install_name @rpath/libAdrenoCompiler.dylib -lz
"""
    build = air / "src/m7-compiler.sh"
    build.write_text(script)
    sp.run(["/bin/zsh", build], env=env, check=True)
    return air


# Six vertices in Layer.metal's page, and one operation in Program.metal's:
# r4 = r0 * k8 + k9, whose result is again the colour of the triangle.
LAYER_DATA = '''data[0]=data[5]=data[10]=data[15]=data[16]=data[17]=1;
    data[22]=2880; data[23]=1920;
    for(int i=0;i<6;i++) {
        float *v=data+32+8*i;
        v[0]=(i==1 || i==3 || i==4) ? 1:-1;
        v[1]=(i==2 || i==4 || i==5) ? -1:1;
        v[3]=v[4]=v[7]=1; v[5]=0.25; v[6]=0.125;
    }'''
PROGRAM_DATA = '''data[16]=data[17]=1;
    data[22]=2880; data[23]=1920;
    uint32_t *word=(uint32_t *)data;
    const uint32_t lanes=0xe4u<<6;
    word[28]=1; word[30]=4u|lanes;
    for(int k=0;k<4;k++) data[160+4*8+k]=2;
    data[160+4*9]=-1; data[160+4*9+1]=-0.25f; data[160+4*9+2]=-0.125f; data[160+4*9+3]=-1;
    word[416]=4u<<4|15u<<8|(9u|lanes)<<16; word[417]=lanes|(8u|lanes)<<16;
    for(int i=0;i<6;i++) {
        float *v=data+64+16*i;
        v[0]=(i==1 || i==3 || i==4) ? 1:-1;
        v[1]=(i==2 || i==4 || i==5) ? -1:1;
        v[3]=v[4]=v[7]=1; v[5]=0.25; v[6]=0.125;
    }'''
PASSES = ("", "over", "half", "halfover")


def capture_layer(root, plugin, out, env):
    """Record replace and premultiplied-over IBs using the same XY/color program."""
    return capture_quads(root, plugin, out, env, "layer", "Layer.metal", LAYER_DATA, (768, 4864), (
        "6b9ed27a95c271337bc627fd2a7cb3923db4c401c79df1bf896e21395e87ab88",
        "ef6d63b71e15f98b8f2e4b2399dfd052df2ff6e2a09a4b22e2d1d0e7c380deec",
        "b0e24bf3cdd0308ca12127b306034051c394a5f1f84e5507b3bb27353622c8a5",
        "515db8738bb90ea18864ecf2c9811b1572d564a37eac87a2d7881dbe4399ae0e"))


def capture_program(root, plugin, out, env):
    """The same four passes for the interpreter of traced shaders."""
    return capture_quads(root, plugin, out, env, "program", "Program.metal", PROGRAM_DATA, (512, 11776), (
        "44092b08efde30c5ad29648b1b18505f6afe630c93f008dc9dc018d95fcc1f59",
        "1dd235e9f933606990f4597d9dc9afc318a9fdaf2de8853b3fcefa9796fd181c",
        "369cb627d785d2f63fc0c1df779e9c9353ee03ecd29b40c2d9ae65d59c859bca",
        "55f1e89bd62033bd562e4763a6d65a1032e050e79855b1591fdb7870064de897"))


def capture_quads(root, plugin, out, env, family, shader_file, page, sizes, digests):
    g = Path(__file__).resolve().parent
    metal = (g/shader_file).read_text()
    base = (plugin/"harness/native-texture.m").read_text()
    start = base.index('return @"#include')
    end = base.index('    if ([name isEqualToString:@"plan-v2"]', start)
    base = base[:start] + 'return @' + json.dumps(metal) + ';\n' + base[end:]
    require(base.count('if ([sourceName isEqualToString:@"uniforms"]) {') == 1, "layer blend selection")
    base = base.replace('    if (scene.indexed) {','''    float data[1024]={0};
    '''+page+'''
    scene.buffers[@"params"]=Buffer(device,data,sizeof(data),@"params");
    scene.buffers[@"pixels"]=Buffer(device,NULL,22118400,@"pixels");
    if (scene.indexed) {''', 1)
    base = base.replace('[encoder setRenderPipelineState:pipeline];','''[encoder setRenderPipelineState:pipeline];
            [encoder setVertexBuffer:scene.buffers[@"params"] offset:0 atIndex:0];
            [encoder setFragmentBuffer:scene.buffers[@"params"] offset:0 atIndex:0];
            [encoder setFragmentBuffer:scene.buffers[@"pixels"] offset:0 atIndex:1];''')
    base = base.replace('vertexCount:3','vertexCount:6')
    sources = ["adreno-ib", "adreno-resource", "adreno-resource-list", "adreno-submit", "adreno-fill-command"]
    u = root / "compat"
    recorder = plugin/"harness/layer.m"
    packets = []
    programs = None
    for slot, digest in enumerate(digests):
        name = (family if family != "layer" else "") + PASSES[slot] or family
        fp16 = slot >= 2
        height = 960 if fp16 else 1920
        source = base.replace('if ([sourceName isEqualToString:@"uniforms"]) {', 'if (YES) {') if slot & 1 else base
        # Same byte extent and immutable bindings on X2-85. Two half-height
        # passes cover a full RGBA16F panel without changing the DMA pool.
        if fp16:
            for old, new in (("MTLPixelFormatBGRA8Unorm", "MTLPixelFormatRGBA16Float"),
                             ("kIOSurfaceBytesPerElement:@4", "kIOSurfaceBytesPerElement:@8"),
                             ("0x42475241u", "0x52476841u"), ("kWidth * 4", "kWidth * 8"),
                             ("4 * w + 63", "8 * w + 63"), ("data[23]=1920", "data[23]=960")):
                require(old in source, "FP16 harness "+old)
                source = source.replace(old, new)
        recorder.write_text(source)
        sp.run(["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=27.0",
                "-fobjc-arc", "-fobjc-arc-exceptions", "-O1", recorder, "-framework", "Foundation",
                "-framework", "Metal", "-framework", "IOSurface", "-framework", "IOKit",
                "-o", out/"layer"], check=True)
        for mode, flags, status in (
                (name+"-ref", ["--golden"], "HOST_METAL_GOLDEN_RENDERED"),
                (name, ["--draw", "--commit", "--ib-abi"], "NATIVE_DRAW_COMMIT_CAPTURED_NOT_SUBMITTED")):
            record = root/(mode+".json")
            sp.run([out/"layer", out/"AdrenoMetal.bundle", record, *flags,
                    "--source", "triangle", "--load", "--size", "2880", str(height), "--out", root/mode],
                   env=env, check=True)
            report = json.loads(record.read_text())
            require(report["stage"] == "finished" and report["status"] == status and
                    report["metal_source"] == metal, mode)
        require(report["device_class"] == "AdrenoMTLDevice" and report["commit"]["reached_native_commit"]
                and report["ib_abi_simulated"] and not report["gpu_submission"], name+" recorder")
        golden = (root/(name+"-ref")/"golden.bgra").read_bytes()
        pixel = struct.pack("<eeee", 1, 0.25, 0.125, 1) if fp16 else struct.pack("<I", 0xffff4020)
        require(golden == pixel*(2880*height), name+" reference")
        snap = root/name
        pair = []
        for kind, stage, size in (("vertex", "vs", sizes[0]), ("fragment", "fs", sizes[1])):
            shader = json.loads((snap/(kind+".program.json")).read_text())
            meta = shader["sidecar"]
            code = bytes.fromhex(shader["code_hex"])
            binary = (snap/(stage+".code.bin")).read_bytes()
            require(shader["type"] == stage.upper() and not shader["pvtmem_size"] and
                    meta["abi_version"] == 6 and meta["chip_id"] == "0x44070031" and
                    meta["compiler_id"] == COMPILER and len(code) == report["shader_bytes"][kind] and
                    len(binary) == size and binary.startswith(code), name+" "+kind)
            pair.append(binary)
        require(programs is None or programs == pair, "identical "+family+" programs")
        programs = pair
        stream = (snap/"commands.bin").read_bytes()
        require(hashlib.sha256(stream).hexdigest() == digest, name+" resource layout")
        sp.run(["xcrun", "clang", "-O2", "-std=c11", "-DM7_"+family.upper()+"="+str(slot), "-Wl,-dead_strip",
                "-I", u, g/"metal_validate.c", *(u/(s+".c") for s in sources),
                "-o", out/"layer-validator"], check=True)
        packet = sp.run([out/"layer-validator"], input=stream, stdout=sp.PIPE, check=True).stdout
        require(len(packet) == (1200+35)*4, name+" IB length")
        packets.append(packet)
    return b"".join(packets+programs)


def capture_window(root, plugin, out, env):
    # An indexed, full-panel BGRA8 final pass. Original MSL compiled on the
    # Mac through SnapMetal and air2ir3. Only a fixed resource layout is legal.
    f = plugin/"harness/native-texture.m"
    s = f.read_text()
    s=s.replace('float2(-0.75,-0.75),float2(0.75,-0.75),float2(0,0.75)','float2(-1,-1),float2(3,-1),float2(-1,3)').replace('fragment float4 fs() { return float4(1,0.25,0.125,1); }','fragment float4 fs(float4 p [[position]], device const uint *pixels [[buffer(0)]]) { uint c=pixels[uint(p.y)*2880u+uint(p.x)]; return float4((c>>16)&255,(c>>8)&255,c&255,c>>24)/255.0f; }')
    s=s.replace('    if (scene.indexed) {','''    uint32_t *frame=malloc(kAllocation);
        for(unsigned n=0;n<kAllocation/4;n++) frame[n]=0x01020305u*n+0x11442993u;
        scene.buffers[@"pixels"]=Buffer(device,frame,kAllocation,@"window");
        free(frame);
        if (scene.indexed) {''',1)
    s=s.replace('[encoder setRenderPipelineState:pipeline];','[encoder setRenderPipelineState:pipeline];\n            [encoder setFragmentBuffer:scene.buffers[@"pixels"] offset:0 atIndex:0];')
    f.write_text(s)
    sp.run(["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=27.0",
            "-fobjc-arc", "-fobjc-arc-exceptions", "-O1", plugin/"harness/native-texture.m",
            "-framework", "Foundation", "-framework", "Metal", "-framework", "IOSurface",
            "-framework", "IOKit", "-o", out/"native"], check=True)
    for mode, flags in (("panel-ref", ["--golden"]), ("panel", ["--draw", "--commit", "--ib-abi"])):
        sp.run([out/"native", out/"AdrenoMetal.bundle", root/(mode+".json"), *flags,
                "--source", "triangle", "--indexed", "--size", "2880", "1920", "--out", root/mode],
               env=env, check=True)
    u = root / "compat"
    sources = ["adreno-ib", "adreno-resource", "adreno-resource-list", "adreno-submit", "adreno-fill-command"]
    sp.run(["xcrun", "clang", "-O2", "-std=c11", "-DM7_WINDOW", "-Wl,-dead_strip", "-I", u,
            Path(__file__).with_name("metal_validate.c"), *(u/(s+".c") for s in sources),
            "-o", out/"window-validator"], check=True)

    snap = root / "panel"
    golden = (root/"panel-ref/golden.bgra").read_bytes()
    require(len(golden)==22118400 and golden == (snap/"pixels.bin").read_bytes() and
            hashlib.sha256(golden).hexdigest()=="213a20afc2a8fd3f7e9071d2a72c837dbad4195896c4a7f8f21f46da4d7c4181",
            "indexed panel reference")
    report = json.loads((root/"panel.json").read_text())
    require(report["status"]=="NATIVE_DRAW_COMMIT_CAPTURED_NOT_SUBMITTED" and
            report["ib_abi_simulated"] and not report["gpu_submission"], "indexed recorder")
    require((snap/"index_buffer.bin").read_bytes()==struct.pack("<HHH",0,1,2), "indices")
    shaders = []
    for name, stage in (("vertex","vs"), ("fragment","fs")):
        shader = json.loads((snap/(name+".program.json")).read_text())
        meta = shader["sidecar"]
        binary = (snap/(stage+".code.bin")).read_bytes()
        require(shader["type"]==stage.upper() and not shader["pvtmem_size"] and
                meta["abi_version"]==6 and meta["chip_id"]=="0x44070031" and
                meta["compiler_id"]==COMPILER and binary.startswith(bytes.fromhex(shader["code_hex"])),
                "panel "+name)
        shaders.append(binary)
    stream = (snap/"commands.bin").read_bytes()
    require(hashlib.sha256(stream).hexdigest()=="597753f4d31ba99e89946fa6cb6456badc748edb9f010e6f41337a4224dce26e",
            "indexed command resources")
    bins = sp.run([out/"window-validator"],input=stream,stdout=sp.PIPE,check=True).stdout
    require(len(bins)==3*(4736+35*4),"indexed IBs")
    return bins+b"".join(shaders)


def capture(args, root):
    plugin = root / "gpu/adreno-kext/plugin"
    plugin.mkdir(parents=True)
    checkout(args.snapintosh, SNAP, root, "compat", "gpu/adreno-kext/include")
    checkout(args.snapmetal, METAL, plugin)
    (root / "gpu/air2ir3").symlink_to(args.air.resolve(), target_is_directory=True)
    specialize(plugin)
    out = root / "out"
    runtime = root / "runtime"
    runtime.mkdir()
    lib = runtime / "libAdrenoCompiler.dylib"
    lib.write_bytes((args.air / "build" / lib.name).read_bytes())
    sp.run(["codesign", "-f", "-s", "-", lib], check=True)
    env = dict(os.environ, OUT=str(out), ADRENO_SHADER_CACHE_PERSIST="0",
               ADRENO_COMPILER_RUNTIME=str(runtime))
    sp.run(["/bin/bash", plugin/"build.sh"], env=env, check=True)
    sp.run(["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=27.0",
            "-fobjc-arc", "-fobjc-arc-exceptions", "-O1", plugin/"harness/native-texture.m",
            "-framework", "Foundation", "-framework", "Metal", "-framework", "IOSurface",
            "-framework", "IOKit", "-o", out/"native"], check=True)
    for mode, flags in (("golden", ["--golden"]), ("snap", ["--draw", "--commit", "--ib-abi"])):
        sp.run([out/"native", out/"AdrenoMetal.bundle", root/(mode+".json"), *flags,
                "--source", "triangle", "--size", "64", "64", "--out", root/mode],
               env=env, check=True)
    u = root / "compat"
    sources = ["adreno-ib", "adreno-resource", "adreno-resource-list", "adreno-submit", "adreno-fill-command"]
    sp.run(["xcrun", "clang", "-O2", "-std=c11", "-Wl,-dead_strip", "-I", u,
            Path(__file__).with_name("metal_validate.c"), *(u/(s+".c") for s in sources),
            "-o", out/"validator"], check=True)
    layers = capture_layer(root, plugin, out, env)
    programs = capture_program(root, plugin, out, env)
    return pack(root, out/"validator"), capture_window(root, plugin, out, env), layers, programs


if __name__ == "__main__":
    import firmware
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("snapintosh", "snapmetal", "air", "firmware"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--mesa", type=Path, help="local Mesa checkout for building air2ir3")
    parser.add_argument("--llvm", type=Path, help="LLVM 22.1.8 prefix with static libraries")
    args = parser.parse_args()
    if bool(args.mesa) != bool(args.llvm):
        parser.error("pass both --mesa and --llvm to build the Mac compiler from source")
    with tempfile.TemporaryDirectory(dir="/tmp") as temp:
        if args.mesa:
            args.air = build_air(args, Path(temp))
        payloads = capture(args, Path(temp))
        for name,payload in zip((firmware.TRIANGLE, firmware.WINDOW, firmware.LAYER, firmware.PROGRAM),payloads):
            digest = hashlib.sha256(payload).hexdigest()
            require((len(payload),digest) == firmware.IMAGES[name], "X2-85 payload "+name)
            dest = args.firmware / name
            if dest.exists() or dest.is_symlink():
                require(not dest.is_symlink() and dest.read_bytes() == payload, "existing payload")
            else:
                with dest.open("xb") as f:
                    f.write(payload)
            print(f"{name} AGX reference and Snapintosh IBs verified, sha256 {digest}")
