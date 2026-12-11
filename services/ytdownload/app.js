"use strict";

const form = document.querySelector("form");
const url = document.querySelector("#url");
const status = document.querySelector("#status");
const inspect = document.querySelector("#inspect");
const options = document.querySelector("#options");
const kind = document.querySelector("#kind");
const height = document.querySelector("#height");
const resolution = document.querySelector("#resolution");
let activeRequest;

function updateResolution() {
    resolution.hidden = kind.value !== "mp4";
    height.disabled = resolution.hidden;
}

async function lookup() {
    if (!url.reportValidity()) return;
    if (activeRequest) activeRequest.abort();
    const request = new AbortController();
    activeRequest = request;
    inspect.disabled = true;
    options.hidden = true;
    status.textContent = "Checking link…";
    try {
        const response = await fetch("formats", {
            method: "POST",
            body: new URLSearchParams({url: url.value, token: form.elements.token.value}),
            signal: request.signal,
        });
        const data = await response.json();
        if (!response.ok) throw new Error(data.error);
        kind.replaceChildren();
        height.replaceChildren();
        if (data.heights.length) kind.add(new Option("MP4 video", "mp4"));
        if (data.audio) kind.add(new Option("MP3 audio", "mp3"));
        for (const value of data.heights) height.add(new Option(value + "p", value));
        updateResolution();
        status.textContent = data.title;
        options.hidden = false;
    } catch (error) {
        if (!request.signal.aborted) {
            status.textContent = error instanceof SyntaxError
                ? "Could not check the link. Reload the page and try again."
                : error instanceof TypeError
                    ? "The download server is on from 08:00 to 22:30 Warsaw time."
                    : error.message;
        }
    } finally {
        if (activeRequest === request) {
            activeRequest = undefined;
            inspect.disabled = false;
        }
    }
}

inspect.addEventListener("click", lookup);
kind.addEventListener("change", updateResolution);
url.addEventListener("input", () => {
    if (activeRequest) activeRequest.abort();
    options.hidden = true;
    status.textContent = "";
});
url.addEventListener("keydown", event => {
    if (event.key === "Enter") {
        event.preventDefault();
        lookup();
    }
});
form.addEventListener("submit", event => {
    if (options.hidden) {
        event.preventDefault();
        lookup();
    }
});

const incoming = new URLSearchParams(location.hash.slice(1)).get("url");
if (incoming) {
    history.replaceState(null, "", location.pathname + location.search);
    url.value = incoming;
    lookup();
}
