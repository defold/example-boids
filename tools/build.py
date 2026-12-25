#!/usr/bin/env python3
# Copyright 2020-2026 The Defold Foundation
# Copyright 2014-2020 King
# Copyright 2009-2014 Ragnar Svensson, Christian Murray
# Licensed under the Defold License version 1.0 (the "License"); you may not use
# this file except in compliance with the License.
#
# You may obtain a copy of the License, together with FAQs at
# https://www.defold.com/license
#
# Unless required by applicable law or agreed to in writing, software distributed
# under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
# CONDITIONS OF ANY KIND, either express or implied. See the License for the
# specific language governing permissions and limitations under the License.

"""Build and run the Defold example on Apple Silicon macOS."""
import argparse
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('command', choices=['build', 'run'])
parser.add_argument('--defold', type=Path, default=os.environ.get('DEFOLD_ROOT'))
parser.add_argument('--bob', type=Path, default=os.environ.get('BOB'), help='Bob JAR from the Defold build to use')
parser.add_argument('--java', default=os.environ.get('JAVA', 'java'))
parser.add_argument('--build-server', help='Override the default Defold build server')
parser.add_argument('--defoldsdk', help='Override the SDK revision, e.g. local for a custom Extender')
args = parser.parse_args()

def run(*command):
    print('+', ' '.join(str(x) for x in command), flush=True)
    subprocess.run([str(x) for x in command], cwd=ROOT, check=True)

if args.command == 'build':
    jar = args.bob
    if not jar and args.defold:
        jar = args.defold / 'com.dynamo.cr/com.dynamo.cr.bob/dist/bob.jar'
    if not jar or not jar.is_file():
        parser.error('Supply --bob or BOB pointing to a matching Bob JAR')
    options = []
    if args.build_server:
        options.extend(['--build-server', args.build_server])
    if args.defoldsdk:
        options.extend(['--defoldsdk', args.defoldsdk])
    run(args.java, '--enable-native-access=ALL-UNNAMED', '-jar', jar.resolve(),
        '--root', ROOT, '--platform', 'arm64-macos', '--architectures', 'arm64-macos',
        '--output', 'build/default', '--variant', 'debug', *options, 'resolve', 'build')
else:
    engine = ROOT/'build/arm64-osx/dmengine'
    if not engine.is_file():
        parser.error('Build the native extensions first with tools/build.py build')
    engine.chmod(engine.stat().st_mode | 0o111)
    run(engine, ROOT/'build/default/game.projectc')
