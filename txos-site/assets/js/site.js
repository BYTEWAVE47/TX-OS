/*
 * TX/OS site — small vanilla helpers: screenshot lightbox and copy buttons.
 * No frameworks, no dependencies.
 */
(function () {
  "use strict";

  var lightbox = document.getElementById("lightbox");
  var lightboxBody = document.getElementById("lightbox-body");
  var lightboxTitle = document.getElementById("lightbox-title");
  var closeButton = lightbox ? lightbox.querySelector(".lightbox-close") : null;
  var lastFocused = null;

  function openLightbox(shot) {
    var terminal = shot.querySelector(".terminal");
    if (!terminal || !lightbox) {
      return;
    }
    lastFocused = document.activeElement;
    lightboxTitle.textContent = shot.getAttribute("data-title") || "Screenshot";
    lightboxBody.innerHTML = "";
    lightboxBody.appendChild(terminal.cloneNode(true));
    lightbox.hidden = false;
    document.body.classList.add("lightbox-open");
    if (closeButton) {
      closeButton.focus();
    }
  }

  function closeLightbox() {
    if (!lightbox || lightbox.hidden) {
      return;
    }
    lightbox.hidden = true;
    lightboxBody.innerHTML = "";
    document.body.classList.remove("lightbox-open");
    if (lastFocused && typeof lastFocused.focus === "function") {
      lastFocused.focus();
    }
  }

  Array.prototype.forEach.call(document.querySelectorAll(".shot"), function (shot) {
    shot.addEventListener("click", function () {
      openLightbox(shot);
    });
  });

  if (lightbox) {
    Array.prototype.forEach.call(lightbox.querySelectorAll("[data-close]"), function (node) {
      node.addEventListener("click", closeLightbox);
    });

    document.addEventListener("keydown", function (event) {
      if (event.key === "Escape") {
        closeLightbox();
      }
    });
  }

  /* ------------------------------------------------------------------ */
  /* Copy buttons                                                        */
  /* ------------------------------------------------------------------ */

  var labels = [];
  var timers = [];

  function setLabel(button, text, resetAfter) {
    var index = labels.indexOf(button);
    if (index === -1) {
      labels.push(button);
      timers.push(0);
      index = labels.length - 1;
    }
    if (!button.getAttribute("data-label")) {
      button.setAttribute("data-label", button.textContent);
    }
    if (timers[index]) {
      clearTimeout(timers[index]);
      timers[index] = 0;
    }
    button.textContent = text;
    if (resetAfter) {
      timers[index] = setTimeout(function () {
        button.textContent = button.getAttribute("data-label") || "Copy";
        timers[index] = 0;
      }, resetAfter);
    }
  }

  function selectNode(node) {
    try {
      var range = document.createRange();
      range.selectNodeContents(node);
      var selection = window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      return true;
    } catch (error) {
      return false;
    }
  }

  function selectOnly(button) {
    var target = document.getElementById(button.getAttribute("data-copy-target"));
    if (!target) {
      return null;
    }
    selectNode(target);
    return target;
  }

  Array.prototype.forEach.call(document.querySelectorAll(".copy-btn"), function (button) {
    button.addEventListener("click", function () {
      var target = selectOnly(button);
      if (!target) {
        return;
      }

      var copied = false;
      try {
        copied = document.execCommand("copy");
      } catch (error) {
        copied = false;
      }

      setLabel(button, copied ? "Copied" : "Press Ctrl+C", copied ? 1500 : 3200);
    });
  });
})();
