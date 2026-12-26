import logging

# INFO logs of the engine carrying the progress: download, and verify (Ameba.verify_images_by_hash())
PROGRESS_LOG_TAGS = ("Programming progress:", "Verify progress:")


class ProgressLogHandler(logging.Handler):
    def __init__(self, callback):
        super().__init__()
        self._cb = callback

    def emit(self, record):
        msg = record.getMessage()
        for tag in PROGRESS_LOG_TAGS:
            if tag in msg:
                try:
                    pct = int(msg.split(tag)[1].strip().rstrip("%"))
                    self._cb(pct)
                except (IndexError, ValueError):
                    pass
                break
