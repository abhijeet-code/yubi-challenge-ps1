FROM gcc:13.2.0-bookworm

WORKDIR /app
COPY Makefile README.md SUBMISSION.md ./
COPY src/ ./src/
COPY tests/ ./tests/
COPY data/ ./data/

RUN make build

CMD ["make", "run"]