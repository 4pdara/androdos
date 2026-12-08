"""Read the subset of Soong's Android.bp syntax that cc modules use.

Modules, properties, strings, lists, booleans, integers, nested maps and
`+` concatenation of lists and strings. Used by the media build to take source
lists and flags from the original Android.bp files rather than copying them.
"""
import re

_TOKEN = re.compile(r'\s+|//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z0-9_.@-]*|-?\d+|[{}\[\]:,=+()]', re.S)


def _tokens(text):
    position, out = 0, []
    while position < len(text):
        match = _TOKEN.match(text, position)
        if not match:
            raise ValueError('Android.bp syntax at %d: %r' % (position, text[position:position + 40]))
        value = match.group(0)
        position = match.end()
        if value.isspace() or value.startswith('//') or value.startswith('/*'):
            continue
        out.append(value)
    return out


class _Parser:
    def __init__(self, text):
        self.tokens, self.index, self.variables = _tokens(text), 0, {}

    def peek(self):
        return self.tokens[self.index] if self.index < len(self.tokens) else None

    def take(self, expected=None):
        value = self.peek()
        if expected is not None and value != expected:
            raise ValueError('Android.bp: expected %r, found %r' % (expected, value))
        self.index += 1
        return value

    def value(self):
        token = self.take()
        if token.startswith('"'):
            result = token[1:-1].encode().decode('unicode_escape')
        elif token == '[':
            result = []
            while self.peek() != ']':
                result.append(self.value())
                if self.peek() == ',':
                    self.take()
            self.take(']')
        elif token == '{':
            result = self.properties('}')
        elif token in ('true', 'false'):
            result = token == 'true'
        elif re.fullmatch(r'-?\d+', token):
            result = int(token)
        elif token == 'select' and self.peek() == '(':
            depth = 0
            while True:
                part = self.take()
                depth += part in '({[' and 1 or 0
                depth -= part in ')}]' and 1 or 0
                if depth == 0 and part == ')':
                    break
            result = None
        else:
            result = self.variables.get(token)
        while self.peek() == '+':
            self.take()
            other = self.value()
            if result is None:
                result = other
            elif other is not None:
                result = result + other
        return result

    def properties(self, end):
        result = {}
        while self.peek() != end:
            key = self.take()
            if self.peek() not in (':', '='):
                raise ValueError('Android.bp: property %r without value' % key)
            self.take()
            result[key] = self.value()
            if self.peek() == ',':
                self.take()
        self.take(end)
        return result

    def modules(self):
        result = []
        while self.peek() is not None:
            name = self.take()
            if self.peek() in ('=', '+'):
                operator = self.take()
                if operator == '+':
                    self.take('=')
                value = self.value()
                self.variables[name] = self.variables.get(name, []) + value if operator == '+' else value
                continue
            self.take('{')
            properties = self.properties('}')
            properties['@type'] = name
            result.append(properties)
        return result


def modules(text):
    """All modules of an Android.bp text, by name."""
    return {module['name']: module for module in _Parser(text).modules() if 'name' in module}


def merged(table, name, arch='x86_64', target=None):
    """A module's properties with its defaults (same file) and one arch merged in.

    Lists are concatenated defaults-first as Soong does; arch and target blocks
    (including arch feature blocks such as ssse3 and sse4_1) are appended.
    """
    module = table[name]
    result = {}
    for default in module.get('defaults', []):
        if default in table:
            for key, value in merged(table, default, arch, target).items():
                if isinstance(value, list):
                    result[key] = result.get(key, []) + value
                else:
                    result.setdefault(key, value)
    def apply(block):
        for key, value in block.items():
            if key in ('arch', 'target', 'defaults', '@type', 'name') or isinstance(value, dict):
                continue
            if isinstance(value, list):
                result[key] = result.get(key, []) + value
            else:
                result[key] = value
    apply(module)
    block = module.get('arch', {}).get(arch, {})
    apply(block)
    for feature in ('ssse3', 'sse4', 'sse4_1', 'sse4_2'):
        if isinstance(block.get(feature), dict):
            apply(block[feature])
    for name_ in ([target] if target else []):
        if isinstance(module.get('target', {}).get(name_), dict):
            apply(module['target'][name_])
    return result
