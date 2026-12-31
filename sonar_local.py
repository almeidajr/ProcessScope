"""Trial: run SonarQube for VS Code's language server without the editor.

python sonar_local.py <extension folder> [file ...]

Run from the repository root after configuring x64-debug. Without files it checks src and tests.
Exits with 1 when there are findings. Throwaway code for issue #181, not a supported tool.
"""
import json, os, pathlib, subprocess, sys, tempfile, threading, time, urllib.request

ext = pathlib.Path(sys.argv[1]).resolve()
root = pathlib.Path.cwd()
database = root / 'out/build/x64-debug/compile_commands.json'
assert database.exists(), f'Configure first: {database} is missing.'
known = [f for d in ('src', 'tests') for f in sorted((root / d).glob('*')) if f.suffix in ('.cpp', '.h')]
files = [pathlib.Path(f).resolve() for f in sys.argv[2:]] or known
# A file without an entry is analyzed with guessed settings, which gives false alarms.
built = {pathlib.Path(e['directory'], e['file']).resolve() for e in json.loads(database.read_text(encoding='utf8'))}
if missing := [f.name for f in files if f.suffix == '.cpp' and f not in built]:
    sys.exit(f'Configure x64-debug again. compile_commands.json has no entry for: {", ".join(missing)}')

# The path-following rules take most of the time and have never found anything here.
slow = """S836 S946 S1232 S1854 S2095 S2107 S2259 S2637 S2755 S3518 S3519 S3520 S3529 S3584 S3588 S3590 S3807 S3949
S4423 S4830 S5272 S5273 S5280 S5283 S5308 S5314 S5332 S5443 S5485 S5486 S5487 S5488 S5489 S5527 S5553 S5782
S5802 S5832 S6214 S6232 S6655""".split()
settings = {'disableTelemetry': True, 'pathToCompileCommands': str(database), 'automaticAnalysis': False,
            'standaloneEnabledLanguages': ['C', 'CPP'], 'rules': {f'cpp:{r}': {'level': 'off'} for r in slow},
            'analyzerProperties': {'sonar.cfamily.threads': str(max(1, os.cpu_count() - 2))}}

home = pathlib.Path(os.environ.get('LOCALAPPDATA', tempfile.gettempdir())) / 'sonar-local-trial'
home.mkdir(exist_ok=True)
# Claude Code sets this variable. With it, the analyzer cannot find the Visual Studio headers and
# silently reports too few findings.
env = {k: v for k, v in os.environ.items() if k.upper() != 'NODEFAULTCURRENTDIRECTORYINEXEPATH'}
env['SONARLINT_USER_HOME'] = str(home)
java = next(ext.glob('jre/*/bin/java.exe'))
server = subprocess.Popen([java, '-Dsonarlint.telemetry.disabled=true', '-jar', ext / 'server/sonarlint-ls.jar', '-stdio',
                           '-analyzers', ext / 'analyzers/sonarjava.jar'],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
lock, ready, port, log = threading.Lock(), threading.Event(), [], []


def send(message):
    body = json.dumps({'jsonrpc': '2.0', **message}).encode()
    with lock:
        server.stdin.write(b'Content-Length: %d\r\n\r\n' % len(body) + body)
        server.stdin.flush()


def answer(method, params):
    if method == 'workspace/configuration':
        return [settings if i.get('section') == 'sonarlint' else None for i in params['items']]
    if method == 'sonarlint/listFilesInFolder':
        return {'foundFiles': [{'fileName': f.name, 'filePath': str(f), 'content': None} for f in known]}
    if method == 'sonarlint/filterOutExcludedFiles':
        return params
    return {'sonarlint/isOpenInEditor': True, 'sonarlint/isIgnoredByScm': False,
            'sonarlint/shouldAnalyseFile': {'shouldBeAnalysed': True, 'reason': None}}.get(method)


def listen():
    while True:
        size = 0
        while line := server.stdout.readline().strip():
            if line.lower().startswith(b'content-length:'):
                size = int(line.split(b':')[1])
        if not size:
            return
        message = json.loads(server.stdout.read(size))
        method, params = message.get('method'), message.get('params')
        if method == 'window/logMessage':
            log.append(params['message'])
        if method == 'sonarlint/embeddedServerStarted':
            port.append(params['port'] if isinstance(params, dict) else params)
        if method == 'sonarlint/didChangePluginStatuses' and any(
                p['language'] == 'CPP' and p['state'] in ('ACTIVE', 'SYNCED') for p in params['pluginStatuses']):
            ready.set()
        if method and 'id' in message:
            send({'id': message['id'], 'result': answer(method, params)})
        elif message.get('id') == 1:
            send({'method': 'initialized', 'params': {}})


threading.Thread(target=listen, daemon=True).start()
folder = {'uri': root.as_uri(), 'name': root.name}
start = time.time()
send({'id': 1, 'method': 'initialize', 'params': {
    'processId': os.getpid(), 'rootUri': folder['uri'], 'workspaceFolders': [folder],
    'capabilities': {'workspace': {'configuration': True, 'workspaceFolders': True}},
    'initializationOptions': {
        'productKey': 'vscode', 'telemetryStorage': str(home / 'usage'), 'productName': 'SonarLint VSCode',
        'productVersion': '6.6.0', 'workspaceName': root.name, 'firstSecretDetected': False, 'showVerboseLogs': True,
        'platform': 'windows', 'architecture': 'x64', 'additionalAttributes': {}, 'enableNotebooks': False,
        'standaloneEnabledLanguages': ['C', 'CPP'], 'clientNodePath': '', 'connections': {'sonarqube': [], 'sonarcloud': []},
        'rules': settings['rules'], 'focusOnNewCode': False, 'automaticAnalysis': False}}})
try:
    # The first run downloads the 160 MB C++ analyzer.
    if not ready.wait(180) or not port:
        sys.exit('The C++ analyzer did not start.\n' + '\n'.join(log[-20:]))
    request = urllib.request.Request(f'http://localhost:{port[0]}/sonarlint/api/analysis/files',
                                     json.dumps({'fileAbsolutePaths': [str(f) for f in files]}).encode(),
                                     {'Content-Type': 'application/json', 'Origin': 'http://localhost'})
    findings = json.load(urllib.request.urlopen(request, timeout=600))['findings']
finally:
    server.kill()
include = [m for m in log if 'MSVC INCLUDE environment variable value:' in m]
if not include or not include[-1].split('value:')[1].strip():
    sys.exit('The analyzer did not find the Visual Studio headers, so its result is incomplete.')
unique = {(f['filePath'].lstrip('/'), f['textRange']['startLine'], f['ruleKey'], f['message']) for f in findings}
for path, line, rule, message in sorted(unique):
    print(f'{os.path.relpath(path, root)}:{line}: {rule} {message}')
print(f'{len(unique)} findings in {len(files)} files, {time.time() - start:.0f} s')
sys.exit(bool(unique))
