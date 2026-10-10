FROM node:20-bookworm-slim

WORKDIR /e2e

# Install Chromium dependencies + fonts + mosquitto
RUN apt-get update && apt-get install -y --no-install-recommends \
    mosquitto \
    libnss3 libnspr4 libatk1.0-0 libatk-bridge2.0-0 libcups2 \
    libdrm2 libxkbcommon0 libxcomposite1 libxdamage1 libxfixes3 \
    libxrandr2 libgbm1 libpango-1.0-0 libcairo2 libasound2 \
    libatspi2.0-0 libwayland-client0 \
    fonts-liberation fontconfig \
    && rm -rf /var/lib/apt/lists/*

# Install dependencies first (cache layer)
COPY package.json package-lock.json* ./
RUN npm ci

# Install only Chromium (~150MB vs ~743MB for all browsers)
RUN npx playwright install chromium

# Copy test source
COPY . .

# Default: run all tests
CMD ["npx", "playwright", "test"]
