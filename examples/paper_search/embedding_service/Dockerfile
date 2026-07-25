FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    HF_HOME=/models

WORKDIR /app

COPY clients/python /tmp/rune-client
COPY examples/paper_search/pyproject.toml ./
COPY examples/paper_search/embedding_service ./embedding_service
COPY examples/paper_search/ingestion ./ingestion

RUN python -m pip install --no-cache-dir /tmp/rune-client ".[model]" \
    && useradd --create-home --uid 10001 app \
    && install -d -o app -g app /models

USER app
EXPOSE 8000

CMD ["python", "-m", "uvicorn", "embedding_service.app:app", "--host", "0.0.0.0", "--port", "8000"]
