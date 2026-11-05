package com.dpsmpx.galdhold;

import android.content.ContentResolver;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import voxel.engine.EngineActivity;

/**
 * Активность игры.
 *
 * Java в этом проекте не было вовсе: манифест объявлял
 * android.app.NativeActivity и hasCode="false". Появилась она ради
 * одного — системного выбора файла.
 *
 * Выбор файла нельзя сделать из нативного кода: диалог открывается
 * через startActivityForResult, а ответ приходит в onActivityResult
 * — метод Activity. Перебор файлов по кругу, который стоял вместо
 * него, требовал от игрока класть мир в единственную известную игре
 * папку и жать кнопку, пока не попадётся нужный.
 *
 * Весь экран без системных панелей — у движка (voxel.engine.EngineActivity).
 */
public class MainActivity extends EngineActivity {

    private static final String TAG = "Galdhold";
    private static final int REQ_PICK_WORLD = 0x5701;

    /** Куда кладётся выбранный файл: игра читает его уже оттуда — из
     *  каталога кэша, а не файлов приложения: копия нужна до загрузки,
     *  в резервную копию Android кэш не уходит, а система чистит его
     *  сама (аудит ИБ, Б5). */
    private static final String PICKED_NAME = "picked_world.ghwrld";

    /** Предел копии — тот же, что у загрузки мира (save::EXPORT_MAX_BYTES,
     *  save_export.h): файл больше игра не примет, копировать его целиком
     *  незачем. Сходство цифр сверяет hostcheck (tests_save.cpp). */
    private static final long MAX_WORLD_BYTES = 256L * 1024L * 1024L;

    /**
     * Выбранный файл готов.
     *
     * @param path полный путь во внутреннем каталоге, или null,
     *             если игрок закрыл диалог, не выбрав ничего.
     */
    private static native void nativeWorldPicked(String path);

    /**
     * Открыть системный выбор файла.
     *
     * Зовётся из нативного кода. Через runOnUiThread, потому что
     * игровой цикл крутится в своём потоке, а активность трогать
     * можно только из главного.
     */
    public void openWorldPicker() {
        runOnUiThread(new Runnable() {
            @Override public void run() {
                try {
                    Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    i.addCategory(Intent.CATEGORY_OPENABLE);
                    // Свой тип файла системе неизвестен, поэтому
                    // показываем всё: иначе список будет пуст.
                    i.setType("*/*");
                    startActivityForResult(i, REQ_PICK_WORLD);
                } catch (Exception e) {
                    Log.w(TAG, "выбор файла не открылся", e);
                    nativeWorldPicked(null);
                }
            }
        });
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != REQ_PICK_WORLD) return;

        final Uri uri = (data != null) ? data.getData() : null;
        if (result != RESULT_OK || uri == null) {
            // Отмена — той же очередью, что и копии: ответы выбора
            // доходят до игры в том порядке, в каком пришли.
            COPY.execute(new Runnable() {
                @Override public void run() { nativeWorldPicked(null); }
            });
            return;
        }

        // Копируем СОДЕРЖИМОЕ, а не путь: выбранный документ может
        // лежать в облаке, на карте или в чужом приложении, и
        // открывать его позже по URI уже будет нельзя — разрешение
        // временное, у этой активности. Копия — сразу, но не в потоке
        // интерфейса (PLAT-003): чтение из облака идёт по сети, до
        // предела в 256 МиБ, и главный поток на нём давал бы «Приложение
        // не отвечает». Игра всё это время ждёт ответа выбора
        // (sys::pickerPending).
        final ContentResolver resolver = getContentResolver();
        final File out = new File(getCacheDir(), PICKED_NAME);
        COPY.execute(new Runnable() {
            @Override public void run() { copyPicked(resolver, uri, out); }
        });
    }

    // Копии выбранного — одним потоком на все: файл копии у них один, и
    // следующий выбор ждёт, пока допишется прошлый.
    private static final ExecutorService COPY = Executors.newSingleThreadExecutor();

    // Скопировать выбранный документ в `out` и сказать игре, что
    // выбрано (nativeWorldPicked — из любого потока: ответ в игре — под
    // замком). Поток копии, не интерфейса.
    private static void copyPicked(ContentResolver resolver, Uri uri, File out) {
        InputStream in = null;
        OutputStream os = null;
        try {
            in = resolver.openInputStream(uri);
            if (in == null) { nativeWorldPicked(null); return; }
            os = new FileOutputStream(out);
            byte[] buf = new byte[64 * 1024];
            int n;
            long total = 0;
            // Больше предела — не мир: копия обрывается сразу за ним, и
            // игра скажет «слишком большой», не заняв места без меры.
            while ((n = in.read(buf)) > 0) {
                os.write(buf, 0, n);
                total += n;
                if (total > MAX_WORLD_BYTES) break;
            }
            os.flush();
            nativeWorldPicked(out.getAbsolutePath());
        } catch (Exception e) {
            Log.w(TAG, "выбранный файл не прочитался", e);
            nativeWorldPicked(null);
        } finally {
            try { if (in != null) in.close(); } catch (Exception ignored) {}
            try { if (os != null) os.close(); } catch (Exception ignored) {}
        }
    }
}
