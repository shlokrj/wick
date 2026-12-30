/** A number whose digits roll to their next value. Read aloud as plain text. */
export function Count({ value }: { value: number }) {
  const text = value.toLocaleString("en-US");
  return (
    <span className="count">
      <span className="unseen">{text}</span>
      <span className="count-reels" aria-hidden="true">
        {[...text].map((character, index) => {
          const place = text.length - index; // Keeps the ones on the ones when a digit is added.
          return /\d/.test(character) ? (
            <span key={place} className="count-digit">
              <span style={{ transform: `translateY(${Number(character) * -10}%)` }}>
                {[..."0123456789"].map((digit) => <span key={digit}>{digit}</span>)}
              </span>
            </span>
          ) : (
            <span key={place}>{character}</span>
          );
        })}
      </span>
    </span>
  );
}
