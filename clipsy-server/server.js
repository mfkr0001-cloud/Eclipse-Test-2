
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

  try {
    const genAI = new GoogleGenerativeAI(apiKey);

    const model = genAI.getGenerativeModel({
      model: process.env.GEMINI_MODEL || "gemini-2.5-flash",
      systemInstruction:
        "Ты Clipsy — дружелюбный помощник внутри Geometry Dash. Отвечай по-русски, если пользователь пишет по-русски. Не утверждай, что можешь нажимать кнопки или менять настройки игры, если приложение отдельно не передало такую возможность."
    });

    const result = await model.generateContent({
      contents: [
        {
          role: "user",
          parts: [{ text: message.trim() }]
        }
      ],
      generationConfig: {
        maxOutputTokens: 500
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
