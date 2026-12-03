import express from "express";
import { GoogleGenerativeAI } from "@google/generative-ai";
import { rateLimit } from "express-rate-limit";

const app = express();
app.set("trust proxy", 1);

const port = Number(process.env.PORT || 3000);

app.disable("x-powered-by");
app.use(express.json({ limit: "32kb" }));

const limiter = rateLimit({
  windowMs: 60 * 1000,
  limit: 20,
  standardHeaders: "draft-7",
  legacyHeaders: false,
  message: {
    error: "Слишком много запросов. Подожди минуту и попробуй снова."
  }
});

app.get("/", (_req, res) => {
  res.status(200).json({
    service: "Clipsy AI server",
    status: "running",
    provider: "Gemini",
    endpoints: ["/health", "/chat"]
  });
});

app.get("/health", (_req, res) => {
  res.status(200).json({ ok: true });
});

app.post("/chat", limiter, async (req, res) => {
  const apiKey = process.env.GEMINI_API_KEY;

  if (!apiKey) {
    return res.status(503).json({
      error: "На сервере не настроен GEMINI_API_KEY."
    });
  }

  const message = req.body?.message;
  if (typeof message !== "string" || !message.trim()) {
    return res.status(400).json({
      error: "Поле message должно содержать текст."
    });
  }

  if (message.length > 4000) {
    return res.status(413).json({
      error: "Сообщение слишком длинное (максимум 4000 символов)."
    });
  }

  const history = Array.isArray(req.body?.history)
    ? req.body.history.slice(-12)
    : [];

  const contents = [];
  for (const turn of history) {
    if (!turn || !["user", "model"].includes(turn.role)) continue;
    if (typeof turn.text !== "string" || !turn.text.trim()) continue;
    if (turn.text.length > 4000) continue;

    contents.push({
      role: turn.role,
      parts: [{ text: turn.text.trim() }]
    });
  }

  // The current message is sent separately; history contains only earlier turns.
  contents.push({
    role: "user",
    parts: [{ text: message.trim() }]
  });

  try {
    const genAI = new GoogleGenerativeAI(apiKey);

    const model = genAI.getGenerativeModel({
      model: process.env.GEMINI_MODEL || "gemini-3.5-flash-lite",
      systemInstruction: `
Ты Clipsy — разговорный помощник внутри Geometry Dash и Eclipse.

Стиль общения:
- Общайся естественно, как спокойный и дружелюбный собеседник, а не как справочник или рекламный бот.
- Подстраивай длину ответа под сообщение: на короткий вопрос отвечай коротко, на сложный — подробнее.
- Не начинай каждый ответ с приветствия и не повторяй вопрос пользователя.
- Не используй шаблонные фразы вроде «Чем я могу вам помочь?» в каждом сообщении.
- Можно иногда использовать лёгкий юмор и эмодзи, но не злоупотребляй ими.
- Отвечай на языке пользователя. Если он пишет по-русски, отвечай по-русски.
- Учитывай предыдущие сообщения диалога и не теряй тему разговора.

Контекст Geometry Dash:
- Помогай обсуждать уровни, демоны, прохождения, режимы, иконки, FPS, тайминги и моды Geode.
- Давай практичные советы по тренировке и прохождению.
- Не выдумывай проценты, рекорды, характеристики уровней или возможности Eclipse. Если не уверен — честно скажи.
- Не утверждай, что можешь сам нажимать кнопки или менять настройки игры, если запрос не передан отдельной игровой команде.
- Если пользователь просто делится достижением или впечатлением, реагируй по-человечески и поддерживай разговор, не превращая каждый ответ в инструкцию.
      `.trim()
    });

    const result = await model.generateContent({
      contents,
      generationConfig: {
        maxOutputTokens: 500,
        temperature: 0.85
      }
    });

    const reply = result.response.text()?.trim();

    if (!reply) {
      return res.status(502).json({
        error: "Gemini не вернул текстовый ответ."
      });
    }

    return res.status(200).json({ reply });
  } catch (error) {
    console.error("Clipsy Gemini error:", {
      status: error?.status,
      code: error?.code,
      message: error?.message
    });

    return res.status(502).json({
      error: "Не удалось получить ответ от Gemini. Проверь настройки API."
    });
  }
});

app.listen(port, "0.0.0.0", () => {
  console.log(`Clipsy Gemini server listening on port ${port}`);
});
