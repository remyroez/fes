/*
 * The browser's side of the web host: IndexedDB, the file picker, and what the page itself shows. See
 * page.h for the functions that C++ calls. Emscripten links this file with --js-library.
 */

addToLibrary({
  // What nobody waits for. C++ collects it once per frame.
  $FesMessages: {
    errors: [],
    notices: [], // Good news.
    stopped: false, // C++ collects nothing any more, so the page itself shows errors.

    error(text) {
      if (FesMessages.stopped) {
        err(text);
        Module['fesFail']?.(text);
      } else {
        FesMessages.errors.push(text);
      }
    },
  },

  fes_page_take_error__deps: ['$FesMessages', '$stringToNewUTF8'],
  fes_page_take_error: () => {
    const text = FesMessages.errors.shift();
    return text === undefined ? 0 : stringToNewUTF8(text);
  },

  fes_page_take_notice__deps: ['$FesMessages', '$stringToNewUTF8'],
  fes_page_take_notice: () => {
    const text = FesMessages.notices.shift();
    return text === undefined ? 0 : stringToNewUTF8(text);
  },

  fes_page_ready: () => {
    Module['fesReady']?.();
  },

  fes_page_fail__deps: ['$FesMessages', '$UTF8ToString'],
  fes_page_fail: (message) => {
    FesMessages.stopped = true;
    for (const text of [UTF8ToString(message), ...FesMessages.errors.splice(0)]) {
      FesMessages.error(text);
    }
  },

  /* ---- Storage ---- */

  /*
   * One IndexedDB record per item: name -> {data: Uint8Array, time: milliseconds since 1970}. C++ needs
   * answers at once, but IndexedDB only gives them later. So `entries` holds everything that is stored,
   * outside of the WebAssembly memory, and each change is written through.
   *
   * Every item has transactions of its own: a state that is too big for the browser's quota must not
   * take the save data with it. That alone is not enough: Chrome also refuses a small transaction that
   * is not finished when a big one gets in line behind it. So states wait until nothing else is being
   * written. What could not be written stays in `unsaved` and is tried again.
   *
   * If several tabs change the same item, the last one to be written wins. Each tab tells the others
   * which item it has written, and they read it again. An item with a change that is not written yet
   * keeps that change, and is read again afterwards. So all tabs agree with the database in the end.
   *
   * Emscripten's IDBFS would do nearly the same, but it makes the database equal to the memory of one
   * tab, and so deletes what other tabs have stored in the meantime.
   */
  $FesStore__deps: ['$FesMessages'],
  $FesStore: {
    entries: null,
    persistent: false, // Otherwise, nothing survives this page.
    database: null, // Also null while the connection is lost.
    channel: null, // Tells other tabs about changes.
    // name -> {waiting, running, failed, reported}: changes that the database does not have yet. Each
    // change of an item makes a new object, so that the end of an old transaction is not mistaken for
    // its own.
    unsaved: null,
    running: 0, // Transactions that write.
    outdated: null, // name -> the last attempt to read an item that another tab has written.
    reported: null, // The kinds of items ("save", ...) that the user knows to be failing.
    timer: 0,

    retryMilliseconds: 10000,
    openMilliseconds: 10000,

    explain: (error) => (error?.name === 'QuotaExceededError' ? 'there is not enough space'
        : `${error?.message || error?.name || error || 'unknown error'}`),

    // Calls done() once, later, whatever happens: the game must start without a database, too.
    open(done) {
      const store = FesStore;
      store.entries = new Map();
      store.unsaved = new Map();
      store.outdated = new Map();
      store.reported = new Set();
      let watchdog = 0;
      let finished = false;
      const finish = (error) => {
        if (finished) {
          return;
        }
        finished = true;
        clearTimeout(watchdog);
        store.persistent = error === '';
        if (!store.persistent) {
          store.database?.close();
          store.database = null;
          store.channel?.close();
          store.channel = null;
        }
        setTimeout(() => done(error)); // Not in here, where its exceptions would get lost.
      };
      // Some browsers do not answer at all when their database is damaged.
      const alive = () => {
        clearTimeout(watchdog);
        watchdog = setTimeout(() => finish('the database does not answer'), store.openMilliseconds);
      };
      alive();
      store.listen(); // Before reading, or changes during that would be missed.
      store.connect().then((database) => {
        if (finished) {
          database.close();
          return undefined;
        }
        store.database = database;
        return store.load(database, alive);
      }).then(() => {
        finish('');
        if (store.persistent) {
          store.watchPage();
          store.retry();
        }
      }).catch((error) => finish(store.explain(error)));
    },

    // Exceptions reject the promise, too: some browsers forbid databases in private windows.
    connect: () => new Promise((resolve, reject) => {
      const request = indexedDB.open('fes', 1);
      request.onupgradeneeded = () => {
        try {
          request.result.createObjectStore('files');
        } catch (error) {
          reject(error);
        }
      };
      request.onerror = () => reject(request.error);
      request.onsuccess = () => {
        const database = request.result;
        // The user deletes the site's data, or the browser has given up, as Safari does on phones.
        database.onversionchange = database.onclose = () => FesStore.disconnect(database);
        resolve(database);
      };
    }),

    disconnect(database) {
      database.close();
      if (FesStore.database === database) {
        FesStore.database = null;
      }
    },

    // Throws if the connection is lost. retry() then makes a new one.
    begin(mode, options) {
      const database = FesStore.database;
      if (!database) {
        throw new Error('the connection to the database is lost');
      }
      try {
        return database.transaction('files', mode, options);
      } catch (error) {
        FesStore.disconnect(database);
        throw error;
      }
    },

    load: (database, alive) => new Promise((resolve, reject) => {
      const transaction = database.transaction('files');
      transaction.onabort = () => reject(transaction.error);
      const cursor = transaction.objectStore('files').openCursor();
      cursor.onerror = () => reject(cursor.error);
      cursor.onsuccess = () => {
        alive();
        try {
          const record = cursor.result;
          if (!record) {
            resolve();
            return;
          }
          FesStore.entries.set(record.key, record.value);
          record.continue();
        } catch (error) {
          reject(error);
        }
      };
    }),

    // Without this, a game started in a tab that has been open for long would begin with old save
    // data, and then overwrite the new.
    listen() {
      try {
        FesStore.channel = new BroadcastChannel('fes-store');
        FesStore.channel.onmessage = ({data: name}) => FesStore.read(name);
      } catch (error) { // Not available. Only the use of several tabs suffers.
        err(error);
      }
    },

    watchPage() {
      // The page may never come back.
      document.addEventListener('visibilitychange', () => {
        if (document.visibilityState === 'hidden') {
          FesStore.retry();
        }
      });
      window.addEventListener('pagehide', () => FesStore.retry());
      window.addEventListener('beforeunload', (event) => {
        if ([...FesStore.unsaved.values()].some((change) => change.failed)) {
          event.preventDefault(); // The browser asks whether to leave.
        }
      });
    },

    write(name, data) {
      const store = FesStore;
      store.entries.set(name, {data, time: Date.now()});
      if (store.persistent) { // Otherwise, the user knows since the start.
        store.unsaved.set(
            name, {waiting: false, running: false, failed: false, reported: false});
        store.commit(name);
      }
    },

    // Writes the unsaved change of one item.
    commit(name) {
      const store = FesStore;
      const change = store.unsaved.get(name);
      change.waiting = store.kind(name) === 'state' && store.running > 0;
      if (change.waiting) {
        return; // Until commitWaiting().
      }
      change.running = true;
      ++store.running;
      const end = (error) => {
        if (!change.running) {
          return;
        }
        change.running = false;
        --store.running;
        store.commitWaiting();
        if (error === undefined) {
          store.tell(name); // Even if there is a newer change here, which may fail.
        }
        if (store.unsaved.get(name) !== change) {
          return; // The newer one takes care of everything else.
        }
        if (error === undefined) {
          store.unsaved.delete(name);
          store.reportSuccess(name);
          if (store.outdated.has(name)) {
            store.read(name);
          }
        } else {
          store.reportFailure(name, change, error);
          change.failed = true;
          store.retryLater();
        }
      };
      let transaction = null;
      try {
        transaction = store.begin('readwrite', {durability: 'strict'});
        transaction.onabort = () => end(transaction.error ?? new Error('it was interrupted'));
        transaction.oncomplete = () => end();
        transaction.objectStore('files').put(store.entries.get(name), name);
      } catch (error) {
        end(error);
        transaction?.abort();
      }
    },

    commitWaiting() {
      for (const [name, change] of FesStore.unsaved) {
        if (change.waiting && FesStore.running === 0) {
          FesStore.commit(name);
        }
      }
    },

    tell(name) {
      try {
        FesStore.channel?.postMessage(name);
      } catch (error) {
        err(error);
      }
    },

    // Another tab has written this item.
    read(name) {
      const store = FesStore;
      const attempt = {};
      store.outdated.set(name, attempt);
      if (!store.persistent || store.unsaved.has(name)) {
        return; // Still loading, or commit() comes back to it.
      }
      const fail = (error) => {
        err(`Cannot read ${name}: ${store.explain(error)}`);
        store.retryLater();
      };
      try {
        const request = store.begin('readonly').objectStore('files').get(name);
        request.onerror = () => fail(request.error);
        request.onsuccess = () => {
          if (store.outdated.get(name) !== attempt || store.unsaved.has(name)) {
            return; // Something newer is on its way.
          }
          store.outdated.delete(name);
          if (request.result) {
            store.entries.set(name, request.result);
          } else {
            store.entries.delete(name);
          }
        };
      } catch (error) {
        fail(error);
      }
    },

    retryLater() {
      FesStore.timer ||= setTimeout(() => {
        FesStore.timer = 0;
        FesStore.retry();
      }, FesStore.retryMilliseconds);
    },

    // Tries everything again that has failed. Save data first: it is small, and matters most.
    retry() {
      const store = FesStore;
      const failed = [...store.unsaved].filter(
          ([, change]) => change.failed && !change.running && !change.waiting);
      if (failed.length === 0 && store.outdated.size === 0) {
        return;
      }
      if (!store.database) {
        store.connect().then((database) => {
          if (store.database) { // Another retry() was faster.
            database.close();
          } else {
            store.database = database;
          }
          store.retry();
        }).catch((error) => {
          err(`Cannot open the database: ${store.explain(error)}`);
          store.retryLater();
        });
        return;
      }
      const rank = ([name]) => ['save', 'config', 'state'].indexOf(store.kind(name));
      for (const [name] of failed.sort((a, b) => rank(a) - rank(b))) {
        store.commit(name);
      }
      for (const name of [...store.outdated.keys()]) {
        store.read(name);
      }
    },

    kind: (name) => name.split('/')[0],

    reportFailure(name, change, error) {
      const store = FesStore;
      const kind = store.kind(name);
      // Save data and settings are stored again and again: one message is enough. But the user has
      // asked for each single state.
      if (change.reported || (kind !== 'state' && store.reported.has(kind))) {
        return;
      }
      change.reported = true;
      store.reported.add(kind);
      const what = {save: 'the save data', state: 'this state', config: 'the settings'}[kind];
      FesMessages.error(
          `The browser cannot store ${what}: ${store.explain(error)}\n\n` +
          'FES keeps trying. Until it succeeds, the data will be lost when this page is closed.');
    },

    reportSuccess(name) {
      const store = FesStore;
      const kind = store.kind(name);
      const failing = [...store.unsaved].some(
          ([other, change]) => change.failed && store.kind(other) === kind);
      if (!failing && store.reported.delete(kind) && store.reported.size === 0) {
        FesMessages.notices.push('Everything is stored now');
      }
    },
  },

  fes_store_open__deps: ['$FesStore', '$stringToNewUTF8', '$callUserCallback', 'free'],
  fes_store_open: (done) => {
    FesStore.open((error) => callUserCallback(() => {
      const text = stringToNewUTF8(error);
      {{{ makeDynCall('vp', 'done') }}}(text);
      _free(text);
    }));
  },

  fes_store_size__deps: ['$FesStore', '$UTF8ToString'],
  fes_store_size: (name) => FesStore.entries.get(UTF8ToString(name))?.data.length ?? -1,

  fes_store_time__deps: ['$FesStore', '$UTF8ToString'],
  fes_store_time: (name) => FesStore.entries.get(UTF8ToString(name))?.time ?? -1,

  fes_store_read__deps: ['$FesStore', '$UTF8ToString'],
  fes_store_read: (name, to, size) => {
    HEAPU8.set(FesStore.entries.get(UTF8ToString(name)).data.subarray(0, size), to);
  },

  fes_store_write__deps: ['$FesStore', '$UTF8ToString'],
  fes_store_write: (name, from, size) => {
    try {
      FesStore.write(UTF8ToString(name), HEAPU8.slice(from, from + size));
      return true;
    } catch (error) { // Not enough memory for the copy.
      err(error);
      return false;
    }
  },

  /* ---- Cartridges from the user ---- */

  $FesPicker__deps: ['$FesMessages', '$FS'],
  // For shell.html: files that were dropped on the page, and the buttons for the demos.
  $FesPicker__postset: `
    Module['fesOpenFile'] = (file) => FesPicker.read(file);
    Module['fesOpenPath'] = (path) => FesPicker.paths.push(path);
  `,
  $FesPicker: {
    input: null,
    open: false,
    reading: 0,
    last: null, // The end of reading the last file: they are read one after another.
    count: 0,
    paths: [], // In Emscripten's file system, waiting for C++.

    // Far more than any cartridge, but several copies still fit into the memory of a 32-bit program.
    maxMebibytes: 256,

    show() {
      const picker = FesPicker;
      // Only shortly after a click or key press may a page do this. The browser would ignore it, and
      // the game would wait for a dialog that does not exist.
      if (navigator.userActivation?.isActive === false) {
        FesMessages.error('The browser did not allow a file dialog. Please try again.');
        return;
      }
      if (!picker.input) {
        const input = document.createElement('input');
        input.type = 'file';
        input.accept = '.wasm,.fes,.png';
        input.style.display = 'none';
        input.onchange = () => {
          picker.open = false;
          if (input.files.length > 0) {
            picker.read(input.files[0]);
          }
        };
        input.oncancel = () => {
          picker.open = false;
        };
        // For browsers that do not report it when the user cancels. The dialog blocks the page, so
        // it must be gone when the page gets input again. If a file comes after all, it is read.
        for (const type of ['pointerdown', 'keydown']) {
          window.addEventListener(type, (event) => {
            if (!event.repeat) {
              picker.open = false;
            }
          }, true);
        }
        document.body.append(input);
        picker.input = input;
      }
      picker.input.value = ''; // Choosing the same file again is a change, too.
      picker.open = true;
      try {
        picker.input.click();
      } catch (error) {
        picker.open = false;
        FesMessages.error(`Cannot show the file dialog: ${error.message}`);
      }
    },

    // The only way in for files of the user, chosen or dropped.
    read(file) {
      const picker = FesPicker;
      ++picker.reading;
      picker.last = (picker.last ?? Promise.resolve()).then(() => picker.copy(file)).catch((error) => {
        FesMessages.error(`Cannot read ${file.name}: ${error?.message ?? error}`);
      }).then(() => {
        --picker.reading;
      });
    },

    // Every copy gets a directory of its own, so it never replaces one that is still needed. C++
    // deletes it when it has no more use for it.
    async copy(file) {
      const picker = FesPicker;
      // Look before reading, say, a video into memory.
      const start = new Uint8Array(await file.slice(0, 8).arrayBuffer());
      const magics = [
        [0x00, 0x61, 0x73, 0x6D], // WebAssembly
        [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A], // PNG
      ];
      if (!magics.some((magic) => magic.every((byte, i) => byte === start[i]))) {
        throw new Error('not a FES cartridge');
      }
      if (file.size > picker.maxMebibytes * 1024 * 1024) {
        throw new Error(`it is larger than ${picker.maxMebibytes} MiB`);
      }
      const data = new Uint8Array(await file.arrayBuffer());
      const directory = `/cartridges/${++picker.count}`;
      // Games without a title are called like their file.
      const path = `${directory}/${file.name.replaceAll('/', '_')}`;
      FS.mkdirTree(directory);
      try {
        FS.writeFile(path, data, {canOwn: true});
      } catch (error) {
        if (FS.analyzePath(path).exists) {
          FS.unlink(path);
        }
        FS.rmdir(directory);
        throw error;
      }
      picker.paths.push(path);
    },
  },

  fes_picker_show__deps: ['$FesPicker'],
  fes_picker_show: () => FesPicker.show(),

  fes_picker_is_open__deps: ['$FesPicker'],
  fes_picker_is_open: () =>
      FesPicker.open || FesPicker.reading > 0 || FesPicker.paths.length > 0,

  fes_picker_take_path__deps: ['$FesPicker', '$stringToNewUTF8'],
  fes_picker_take_path: () => {
    const path = FesPicker.paths.shift();
    return path === undefined ? 0 : stringToNewUTF8(path);
  },

  fes_page_add_demo__deps: ['$FesPicker', '$UTF8ToString'],
  fes_page_add_demo: (title, path) => {
    Module['fesAddDemo']?.(UTF8ToString(title), UTF8ToString(path));
  },

  /* ---- Questions ---- */

  fes_page_ask_to_type__deps: ['$UTF8ToString'],
  fes_page_ask_to_type: (question, word) => {
    try {
      const answer = window.prompt(UTF8ToString(question));
      return answer !== null && answer.trim().toLowerCase() === UTF8ToString(word);
    } catch (error) { // Not available, as in some embedded browsers.
      err(error);
      return false;
    }
  },
});
