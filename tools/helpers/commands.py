from __future__ import annotations


def build_command_arguments(command: str, /, **values) -> list[str]:
    arguments = []
    for word in command.split():
        value = values.get(word[1:-1]) if word.startswith("{") and word.endswith("}") else None
        if isinstance(value, (list, tuple)):
            arguments.extend(str(item) for item in value)
        else:
            arguments.append(word.format(**values))
    return arguments
