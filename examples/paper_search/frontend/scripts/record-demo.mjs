// Records real searches for the public demo, where no engine is running.
// Start the local demo with the 100,000 papers, then: node scripts/record-demo.mjs
import { mkdir, rm, writeFile } from "node:fs/promises";

const SITE = process.env.SITE ?? "http://127.0.0.1:3000";
const OUT = new URL("../public/demo/", import.meta.url);
const DEPTHS = [8, 16, 32, 64, 128, 256, 512];
const USUAL = 64;

const QUESTIONS = `
Robots that grasp new objects
Why language models make things up
Finding tumors with few labels
How do language models retrieve and reason over scientific knowledge?
Teaching robots from human videos
Robots that walk on rough ground
Drones that fly without GPS
Self-driving cars in bad weather
Planning a path through a crowd
Robots that follow spoken instructions
Soft robots and flexible grippers
Robot teams that work together
Making language models smaller and faster
Training language models with human feedback
Long documents that do not fit in memory
Language models that write code
Finding bugs in software automatically
Language models that use tools
Agents that browse the web
Teaching models to do math step by step
Translation for languages with little data
Detecting text written by AI
Bias and fairness in language models
Jailbreaks and how to stop them
Checking facts with search results
Summarizing long conversations
Speech recognition in noisy rooms
Making synthetic voices sound natural
Generating music from text
Separating instruments in a song
Generating images from text
Making videos from a single picture
Editing photos with plain words
Turning photos into 3D scenes
Detecting deepfakes
Recognizing faces with privacy
Counting objects in crowded images
Satellite images for farming
Tracking objects in video
Reading text in photos
Describing images for blind users
Understanding charts and tables
Medical images with missing data
Predicting disease from health records
AI that helps doctors explain a diagnosis
Designing new drugs with machine learning
Predicting how proteins fold
Reading brain signals
Detecting heart problems from wearables
Predicting the weather with neural networks
Saving energy in data centers
Forecasting electricity demand
Solving physics equations with neural networks
Discovering new materials
Learning without sharing private data
Attacks that poison training data
Keeping secrets in the cloud
Finding malware with machine learning
Spotting fraud in payments
Security of smart contracts
Encryption that survives quantum computers
Quantum computing for optimization
Correcting errors in wireless signals
Faster internet with smarter routing
Satellite networks
Databases that tune themselves
Finding similar vectors quickly
Searching across text and images
Recommending movies without filter bubbles
Ranking search results fairly
Faster graph algorithms
Graph neural networks for molecules
Scheduling jobs on many machines
Chips built for neural networks
Running AI on tiny devices
Explaining why a model made a decision
Models that know when they are unsure
Learning from very few examples
Models that keep learning without forgetting
Reinforcement learning in games
How people trust AI advice
Chatbots for mental health
AI tutors for students
Students using ChatGPT in class
Virtual reality that feels natural
Eye tracking in interfaces
Rules and laws for AI
Jobs changed by AI
Misinformation on social media
How news spreads online
Proving programs correct
Fair ways to split resources
Auctions and online markets
Traffic prediction in cities
Simulating crowds and cities
`.trim().split("\n");

async function search(query, depth) {
  const reply = await fetch(`${SITE}/api/search`, {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ query, depth, topK: 8, filters: {} }),
  });
  const body = await reply.json();
  if (!reply.ok) throw new Error(body.error);
  return body;
}

const status = await (await fetch(`${SITE}/api/status`)).json();
if (!status.ready) throw new Error("The local demo is not running.");
await rm(OUT, { recursive: true, force: true });
await mkdir(OUT, { recursive: true });
for (const query of QUESTIONS.slice(0, 5)) await search(query, USUAL); // Warm up first.

for (const [index, query] of QUESTIONS.entries()) {
  const depths = {};
  for (const depth of DEPTHS) {
    const reply = await search(query, depth);
    if (depth === USUAL) {
      await writeFile(new URL(`${index}.json`, OUT), JSON.stringify(reply));
    } else {
      depths[depth] = {
        found: reply.found,
        wickMs: reply.timing.wickMs,
        trace: reply.trace,
      };
    }
  }
  await writeFile(new URL(`${index}.depths.json`, OUT), JSON.stringify(depths));
}
const index = { records: status.records, recorded: new Date().toISOString().slice(0, 10), questions: QUESTIONS };
await writeFile(new URL("../lib/recorded.json", import.meta.url), `${JSON.stringify(index, null, 2)}\n`);
console.log(`Recorded ${QUESTIONS.length} searches.`);
