import express from "express";
import OpenAI from "openai";
import { rateLimit } from "express-rate-limit";

const app = express();
app.set("trust proxy", 1);                                                                             const port = Number(process.env.PORT || 3000);

app.disable("x-powered-by");
app.use(express.json({ limit: "32kb" }));

const limiter = rateLimit({
  windowMs: 60 * 1000,
  limit: 20,
  standardHeaders: "draft-7",
  legacyHeaders: false,
  message: { error: "Слишком много запросов. Подожди минуту и попробуй снова." }
});

app.get("/", (_req, res) => {
  res.status(200).json({
    service: "Clipsy AI server",
    status: "running",
    endpoints: ["/health", "/chat"]
  });
});

app.get("/health", (_req, res) => {
  res.status(200).json({ ok: true });
});

app.post("/chat", limiter, async (req, res) => {
  const apiKey = process.env.OPENAI_API_KEY;
  if (!apiKey) {
    return res.status(503).json({ error: "На сервере не настроен OPENAI_API_KEY." });
  }

  const message = req.body?.message;
  if (typeof message !== "string" || !message.trim()) {
    return res.status(400).json({ error: "Поле message должно содержать текст." });
  }
  if (message.length > 4000) {
    return res.status(413).json({ error: "Сообщение слишком длинное (максимум 4000 символов)." });
  }

  try {
    const client = new OpenAI({ apiKey });
    const response = await client.responses.create({
      model: process.env.OPENAI_MODEL || "gpt-4.1-mini",
      instructions:
        "Ты Clipsy — дружелюбный помощник внутри Geometry Dash. Отвечай по-русски, если пользователь пишет по-русски. Не утверждай, что можешь нажимать кнопки или менять настройки игры, если приложение отдельно не передало такую возможность.",
      input: message.trim(),
      max_output_tokens: 500
    });

    const reply = response.output_text?.trim();
    if (!reply) {
      return res.status(502).json({ error: "Модель не вернула текстовый ответ." });
    }
    return res.status(200).json({ reply });
  } catch (error) {
    // Do not return provider details or secrets to the client.
    console.error("Clipsy OpenAI error:", {
  status: error?.status,
  code: error?.code,
  type: error?.type,
  message: error?.message
});
    return res.status(502).json({ error: "Не удалось получить ответ от AI. Проверь настройки сервера и API." });
  }
});

app.use((error, _req, res, _next) => {
  if (error instanceof SyntaxError && "body" in error) {
    return res.status(400).json({ error: "Некорректный JSON." });
  }
  console.error("Server error:", error?.name || "unknown error");
  return res.status(500).json({ error: "Внутренняя ошибка сервера." });
});

app.listen(port, "0.0.0.0", () => {
  console.log(`Clipsy server listening on port ${port}`);
});
