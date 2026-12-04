class HfbError(Exception):
    pass


class ParseError(HfbError):
    def __init__(self, msg, line=None, src=None):
        self.line = line
        super().__init__(f"{src or 'schema'}:{line}: {msg}" if line else msg)


class Unsupported(HfbError):
    """Construct exists in the source language but has no IR equivalent."""
    pass


class ConversionError(HfbError):
    pass
