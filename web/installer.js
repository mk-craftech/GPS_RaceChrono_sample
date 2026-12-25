const status = document.querySelector("#installer-status");

if (!window.isSecureContext || !("serial" in navigator)) {
  status.textContent = "書き込みにはPCのChromeまたはEdgeでこのページを開いてください。HTTPSまたはlocalhostが必要です。";
} else {
  try {
    await import("https://unpkg.com/esp-web-tools@10.5.2/dist/web/install-button.js?module");
    await customElements.whenDefined("esp-web-install-button");
    for (const installer of document.querySelectorAll("esp-web-install-button")) {
      installer.hidden = false;
    }
    status.hidden = true;
  } catch {
    status.textContent = "書き込みツールを読み込めませんでした。インターネット接続を確認して、ページを再読み込みしてください。";
  }
}
