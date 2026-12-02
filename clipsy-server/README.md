# Clipsy server

Small Node.js backend that keeps the OpenAI API key on Render instead of inside the Geode mod.

## Render settings

- Runtime: Node
- Root Directory: `clipsy-server`
- Build Command: `npm install`
- Start Command: `npm start`
- Environment variable: `OPENAI_API_KEY` (the real key belongs in Render only)
- Optional environment variable: `OPENAI_MODEL` (default: `gpt-4.1-mini`)

## Endpoints

- `GET /health` — returns `{"ok":true}` when the service is running.
- `POST /chat` — accepts `{"message":"Hello"}` and returns `{"reply":"..."}`.

The `/chat` endpoint has a basic per-IP rate limit. Before making the endpoint public or connecting it to a released mod, add stronger access controls and usage limits. A client-side token embedded in a mod is not a reliable secret.

## Local run

1. Install Node.js 20 or newer.
2. Run `npm install`.
3. Set `OPENAI_API_KEY` in your shell environment.
4. Run `npm start`.
