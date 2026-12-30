FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1

WORKDIR /app

COPY clients/python /tmp/wick-client
COPY examples/paper_search/pyproject.toml ./
COPY examples/paper_search/embedding_service ./embedding_service
COPY examples/paper_search/ingestion ./ingestion
COPY examples/paper_search/data ./data

RUN python -m pip install --no-cache-dir /tmp/wick-client . \
    && useradd --create-home --uid 10001 app \
    && chown -R app:app /app

USER app

CMD ["python", "-m", "ingestion.ingest", "--wick-url", "http://wick:8080", "--embedding-url", "http://embeddings:8000", "--corpus", "/app/data/papers.json", "--batch-size", "256", "--reset"]
