#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the TTT2 port authors
"""Build the neural-rendering engine root the plugin loads (dlss5/root).

    python3 -I build_nr_root.py --source <DLSSNR-AMD source> --out <root> [--glslang PATH] [--commit ID] [--jobs N]
                                   [--system linux|windows]

What is compiled, from which file and with which defines, is all read from the engine's source: its pipelines.json, in
the system's own tree, linux/ or windows/ (--system, else the one this runs on). Written into the layout the engine
expects of an installed one:

    <root>/dlssnr-amd/shaders/            the network (g_*.spv) and its marker files (shader-constants.txt, ...)
    <root>/dlssnr-amd/shaders/temporal/   its parts that know the frame before, and the motion estimator
    <root>/dlssnr-amd/shaders/runtime/    the passes around it
    <root>/ttt2-nr-root.txt               what was built (the source's commit, glslang's version)

The Windows network's shaders go through two of the engine's own scripts first (they write loops out for AMD's compiler
there), run from its source. Only the default network is built, the one both model files share. The host code must
have the same constants: plugins/nr/CMakeLists.txt reads them from the same source, and the engine compares them.
"""
import argparse
import ast
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


class Engine:
    """The engine's source of one system."""

    def __init__(self, source, system):
        self.system, self.tree = system, source / system
        self.network, self.passes = self.tree / 'shaders' / 'rdna4', self.tree / 'shaders' / 'passes'
        self.table = json.loads((self.network / 'pipelines.json').read_text(encoding='utf-8'))

    def modules(self):
        """Every module to make: its path below shaders/ -> (its GLSL file, its defines)."""
        kernels, variants, styled = self.table['pipelines'], self.table['variants'], self.table['style_grade']
        plain = {'g_' + n: (k['source'], k['defines']) for n, k in kernels.items()}
        later = {'temporal/' + n: (kernels[v['base']]['source'], kernels[v['base']]['defines'] + v['add'])
                 for n, v in variants.items()}
        made = {**plain, **later}
        # The network's looks: the same modules once more for each way the engine has of applying one.
        chosen = ['g_' + n for n in styled['pipelines']] + ['temporal/' + n for n in styled['variants']]
        for ending, key in ('_grade', 'add'), ('_grade_accel', 'accel_add'):
            made.update({n + ending: (made[n][0], made[n][1] + styled[key]) for n in chosen})
        found = {n + '.spv': (self.network / file, defines) for n, (file, defines) in made.items()}
        for folder, start in ('temporal', 'motion_'), ('runtime', 'runtime_'):
            for file in sorted(self.passes.glob(start + '*.comp')):
                found['%s/%s.spv' % (folder, file.stem)] = (file, [])
        return found

    def scripts(self, shader):
        """The engine's scripts a network shader goes through before it is compiled (Windows)."""
        if self.system != 'windows' or shader.parent != self.network:
            return []
        build = self.tree / 'build'
        if not hasattr(self, 'unrolled'):       # (which ones the second is for: as the engine's own build has it)
            code = ast.parse((build / 'build_network.py').read_text(encoding='utf-8'))
            self.unrolled = next(ast.literal_eval(n.value) for n in code.body
                                 if isinstance(n, ast.Assign) and n.targets[0].id == 'UNROLLED')
        return [build / 'quad_quant_glsl.py'] + ([build / 'unroll_glsl.py'] if shader.name in self.unrolled else [])


class Failed(Exception):
    pass


def program(*command):
    """A program run without a window -> what it wrote; Failed with it when it did not work."""
    done = subprocess.run([str(c) for c in command], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, encoding='utf-8', errors='replace',
                          creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    if done.returncode:
        raise Failed(done.stdout)
    return done.stdout


def make(engine, glslang, target, shader, defines):
    options = ['-I%s' % folder for folder in (engine.network / 'include', engine.passes / 'include')]
    options += ['-D' + d for d in defines]
    scripts, written = engine.scripts(shader), None
    try:
        if scripts:
            written = target.with_suffix('.comp')
            written.write_text(program(glslang, '-E', *options, shader), encoding='utf-8', newline='\n')
            for script in scripts:
                program(sys.executable, '-I', '-X', 'utf8', script, written, written)
            shader, options = written, []
        program(glslang, '-V', '--target-env', 'vulkan1.3', *options, shader, '-o', target)
    except Failed as e:
        return '%s: %s' % (target.name, e)
    finally:
        if written:
            written.unlink(missing_ok=True)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--source', type=Path, required=True, help='DLSSNR-AMD source (the pinned MIT tag)')
    parser.add_argument('--out', type=Path, required=True, help='engine root to (re)create')
    parser.add_argument('--glslang', default=shutil.which('glslangValidator') or 'glslangValidator')
    parser.add_argument('--commit', default='unknown', help="the source's commit, for the record (ttt2-nr-root.txt)")
    parser.add_argument('--system', choices=['linux', 'windows'], default='windows' if os.name == 'nt' else 'linux')
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 1)
    args = parser.parse_args()

    engine = Engine(args.source.resolve(), args.system)
    shaders = args.out.resolve() / 'dlssnr-amd' / 'shaders'
    shutil.rmtree(shaders, ignore_errors=True)
    modules = engine.modules()
    for name in modules:
        (shaders / name).parent.mkdir(parents=True, exist_ok=True)

    with ThreadPoolExecutor(max(1, args.jobs)) as pool:
        wrong = [text for text in pool.map(
            lambda item: make(engine, args.glslang, shaders / item[0], *item[1]), modules.items()) if text]
    if wrong:
        sys.exit('\n'.join(wrong[:5] + ['error: %d of %d shaders failed' % (len(wrong), len(modules))]))

    for name, lines in engine.table['markers'].items():
        text = lines if isinstance(lines, str) else '\n'.join(lines)
        for folder in [shaders] + ([shaders / 'temporal'] if name == 'shader-constants.txt' else []):
            (folder / name).write_text(text + '\n', encoding='utf-8', newline='\n')

    version = program(args.glslang, '--version').partition('\n')[0].strip()
    (args.out / 'ttt2-nr-root.txt').write_text(
        'commit %s\narch rdna4\nsystem %s\nglslang %s\nshaders %d\n' % (args.commit, args.system, version, len(modules)),
        encoding='utf-8', newline='\n')
    print('%d shaders of DLSSNR-AMD %s in %s' % (len(modules), args.commit[:12], shaders))


if __name__ == '__main__':
    main()
